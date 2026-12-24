/*
 * wiirc - native IRC client for the Nintendo Wii
 * devkitPPC + libogc + libwiikeyboard
 *
 * Input:  USB keyboard or on-screen keyboard (typing), Wii Remote (navigation)
 * Network: plain TCP (no TLS), usually port 6667
 * Config:  sd:/apps/wiirc/wiirc.cfg  (or usb:/apps/wiirc/wiirc.cfg)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <ctype.h>
#include <strings.h>
#include <poll.h>
#include <gccore.h>
#include <network.h>
#include <fat.h>
#include <wiiuse/wpad.h>
#include <wiikeyboard/keyboard.h>

#define MAX_LINES    512
#define LINE_LEN     256
#define INPUT_LEN    400
#define RBUF_LEN     4096
#define CFG_LEN      96
#define MAX_SERVERS  8
#define MAX_CHANNELS 8
#define HIST_LEN     20
#define HIST_LINE    400
#define OSK_H        7      /* rows used by the on-screen keyboard */

#define C_RESET   "\x1b[0m"
#define C_TITLE   "\x1b[36;1m"
#define C_SEL     "\x1b[33;1m"
#define C_DIM     "\x1b[30;1m"
#define C_ERR     "\x1b[31;1m"
#define C_OK      "\x1b[32;1m"
#define C_BAR     "\x1b[46;30m"

/* ---------- types & globals ---------- */

typedef enum { ST_MENU, ST_FORM, ST_HELP, ST_CHAT, ST_POPUP, ST_OSK } state_t;

typedef struct {
    char name[CFG_LEN];
    char host[CFG_LEN];
    int  port;
    char channel[CFG_LEN];
    char password[CFG_LEN];
} server_t;

static server_t servers[MAX_SERVERS];
static int      nservers = 0;
static server_t active;

static char g_nick[CFG_LEN];
static char g_user[CFG_LEN];
static char g_real[CFG_LEN];

static state_t state = ST_MENU;
static int need_clear = 1;
static int dirty = 1;
static int running = 1;

static void *xfb = NULL;
static GXRModeObj *rmode = NULL;
static int con_cols = 80, con_rows = 30;

/* home menu / form */
static int  menu_sel = 0;
static char menu_msg[128] = "";
static char form[4][CFG_LEN];
static int  form_sel = 0;                 /* 0..3 fields, 4 = Connect */
static int  nick_only_form = 0;
static const char *form_labels[4] = { "Host", "Port", "Nickname", "Channel" };

/* HOME popup menu */
static state_t popup_return = ST_MENU;
static int  popup_sel = 0;
static int  popup_ids[4];
static char popup_msg[128] = "";

/* on-screen keyboard */
static state_t osk_return = ST_CHAT;
static int osk_row = 1, osk_col = 0, osk_layer = 0;
static const char *osk_layers[3][4] = {
    { "1234567890", "qwertyuiop", "asdfghjkl'",  "zxcvbnm,./" },
    { "1234567890", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM<>?" },
    { "!@#$%^&*()", "-_=+[]{}|~", ";:'\"<>?/\\`", ",.?!'\"-_/\\" },
};

/* chat */
static char log_lines[MAX_LINES][LINE_LEN];
static int  log_head = 0, log_count = 0, scroll_off = 0;
static char input[INPUT_LEN];
static int  input_len = 0;
static s32  sock = -1;
static int  registered = 0;
static int  net_ready = 0;
static char cur_nick[CFG_LEN];
static char cur_chan[CFG_LEN] = "";
static char joined_channels[MAX_CHANNELS][CFG_LEN];
static int  joined_count = 0;
static int  current_channel = -1;
static char command_history[HIST_LEN][HIST_LINE];
static int  history_count = 0;
static int  history_view = -1;
static char history_draft[HIST_LINE];
static char rbuf[RBUF_LEN];
static int  rlen = 0;
static int  kbd_ok = 0;
static int  want_menu = 0;
static time_t reconnect_at = 0;

static void redraw(void);
static void on_key(u16 sym);

static void set_state(state_t s)
{
    state = s;
    need_clear = 1;
    dirty = 1;
}

/* ---------- chat logs ---------- */

static void push_line(const char *s)
{
    int slot;
    if (log_count < MAX_LINES) {
        slot = (log_head + log_count) % MAX_LINES;
        log_count++;
    } else {
        slot = log_head;
        log_head = (log_head + 1) % MAX_LINES;
    }
    strncpy(log_lines[slot], s, LINE_LEN - 1);
    log_lines[slot][LINE_LEN - 1] = 0;
    if (scroll_off > 0 && scroll_off < log_count - 1)
        scroll_off++;
    dirty = 1;
}

static void addline(const char *fmt, ...)
{
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);

    for (char *p = tmp; *p; p++)
        if ((unsigned char)*p < 32) *p = ' ';

    int width = con_cols - 1;
    if (width < 20) width = 20;
    if (width > LINE_LEN - 1) width = LINE_LEN - 1;

    size_t len = strlen(tmp);
    if (len == 0) { push_line(""); return; }

    size_t pos = 0;
    while (pos < len) {
        size_t chunk = len - pos;
        char out[LINE_LEN];
        if (chunk > (size_t)width) {
            chunk = width;
            size_t k = chunk;
            while (k > (size_t)(width / 2) && tmp[pos + k] != ' ') k--;
            if (k > (size_t)(width / 2)) chunk = k;
        }
        memcpy(out, tmp + pos, chunk);
        out[chunk] = 0;
        push_line(out);
        pos += chunk;
        while (pos < len && tmp[pos] == ' ') pos++;
    }
}

/* ---------- drawing ---------- */

static void draw_chat(void)
{
    int reserve = (state == ST_OSK) ? OSK_H : 0;
    int log_rows = con_rows - 2 - reserve;
    if (log_rows < 1) log_rows = 1;
    int w = con_cols - 1;

    int max_scroll = log_count > log_rows ? log_count - log_rows : 0;
    if (scroll_off > max_scroll) scroll_off = max_scroll;
    if (scroll_off < 0) scroll_off = 0;

    int end = log_count - scroll_off;
    int start = end - log_rows;

    for (int r = 0; r < log_rows; r++) {
        int i = start + r;
        printf("\x1b[%d;1H", r + 1);
        if (i >= 0 && i < log_count)
            printf("%-*.*s", w, w, log_lines[(log_head + i) % MAX_LINES]);
        else
            printf("%-*s", w, "");
    }

    char status[512];
    char channel_status[CFG_LEN + 16];
    if (cur_chan[0]) {
        snprintf(channel_status, sizeof(channel_status), "%s%s%d/%d",
                 cur_chan, joined_count > 1 ? "  " : " ",
                 current_channel + 1, joined_count);
    } else {
        snprintf(channel_status, sizeof(channel_status), "(no channel)");
    }
    snprintf(status, sizeof(status), " %s | %s on %s%s | A reconnect  +/- scroll  LEFT/RIGHT channel",
             sock >= 0 ? (registered ? "online" : "connecting") : "offline",
             cur_nick, channel_status,
             scroll_off ? " | SCROLLED" : "");
    printf("\x1b[%d;1H" C_BAR "%-*.*s" C_RESET, con_rows - 1 - reserve, w, w, status);

    int avail = w - 3;
    const char *shown = input;
    if (input_len > avail) shown = input + (input_len - avail);
    printf("\x1b[%d;1H> %-*.*s", con_rows - reserve, avail, avail, shown);
}

static int menu_count(void) { return nservers + 4; }   /* servers + Custom + Nickname + Help + Exit */

static void draw_menu(void)
{
    printf("\x1b[1;1H");
    printf(C_TITLE
           "  +------------------------------------+\n"
           "  |             w i i r c   1.1          |\n"
           "  |      IRC client for Nintendo Wii   |\n"
           "  +------------------------------------+\n" C_RESET "\n");

    printf("  Nickname : " C_OK "%s" C_RESET "\n", g_nick[0] ? g_nick : "(choose one)");
    printf("  Keyboard : %s\n\n",
           kbd_ok ? C_OK "USB keyboard connected" C_RESET
                  : C_ERR "no USB keyboard - use HOME menu" C_RESET);

    printf("  Choose a server:\n\n");

    int count = menu_count();
    for (int i = 0; i < count; i++) {
        char label[160];
        if (i < nservers)
            snprintf(label, sizeof(label), "%-16.16s %s:%d", servers[i].name, servers[i].host, servers[i].port);
        else if (i == nservers)
            snprintf(label, sizeof(label), "Custom server...");
        else if (i == nservers + 1)
            snprintf(label, sizeof(label), "Choose nickname...");
        else if (i == nservers + 2)
            snprintf(label, sizeof(label), "Help");
        else
            snprintf(label, sizeof(label), "Exit");

        if (i == menu_sel)
            printf(C_SEL "  > %d. %-*.*s" C_RESET "\n", i + 1, con_cols - 10, con_cols - 10, label);
        else
            printf("    %d. %-*.*s\n", i + 1, con_cols - 10, con_cols - 10, label);
    }

    printf("\n  " C_DIM "UP/DOWN: select   A / Enter: open   HOME: menu" C_RESET "\n");
    if (menu_msg[0]) printf("\n  " C_ERR "%-*.*s" C_RESET "\n", con_cols - 4, con_cols - 4, menu_msg);
}

static void draw_form(void)
{
    printf("\x1b[1;1H");
    if (nick_only_form) {
        char val[CFG_LEN + 2];
        snprintf(val, sizeof(val), "%s%s", form[2], form_sel == 2 ? "_" : "");
        printf(C_TITLE "  Choose nickname\n" C_RESET "\n");
        printf("  Choose the name other people will see in IRC.\n");
        printf("  Type with USB keyboard or HOME > On-screen keyboard.\n\n");
        if (form_sel == 2)
            printf(C_SEL "  > Nickname: %-*.*s" C_RESET "\n", 50, 50, val);
        else
            printf("    Nickname: %-*.*s\n", 50, 50, form[2]);
        printf("\n");
        if (form_sel == 4) printf(C_SEL "  > [ Save nickname ]" C_RESET "\n");
        else               printf("    [ Save nickname ]\n");
        printf("\n  " C_DIM "TAB/Enter: continue/save   B/ESC: back" C_RESET "\n");
        if (menu_msg[0]) printf("\n  " C_ERR "%-*.*s" C_RESET "\n", con_cols - 4, con_cols - 4, menu_msg);
        return;
    }

    printf(C_TITLE "  Custom server\n" C_RESET "\n");
    printf("  Type with a USB keyboard or HOME > On-screen keyboard.\n");
    printf("  TAB/Enter: next field   ESC or B: back\n\n");

    for (int i = 0; i < 4; i++) {
        char val[CFG_LEN + 2];
        snprintf(val, sizeof(val), "%.*s%s", CFG_LEN - 1, form[i],
                 i == form_sel ? "_" : "");
        if (i == form_sel)
            printf(C_SEL "  > %-9s: %-*.*s" C_RESET "\n", form_labels[i], 50, 50, val);
        else
            printf("    %-9s: %-*.*s\n", form_labels[i], 50, 50, val);
    }
    printf("\n");
    if (form_sel == 4) printf(C_SEL "  > [ Connect ]" C_RESET "\n");
    else               printf("    [ Connect ]\n");
    printf("\n  " C_DIM "UP/DOWN: change field   A: connect   B: back   HOME: menu" C_RESET "\n");
    if (menu_msg[0]) printf("\n  " C_ERR "%-*.*s" C_RESET "\n", con_cols - 4, con_cols - 4, menu_msg);
}

static void draw_help(void)
{
    printf("\x1b[1;1H");
    printf(C_TITLE "  Help\n" C_RESET "\n");
    printf("  In a chat (USB keyboard or on-screen keyboard):\n\n");
    printf("    Main menu: choose \"Choose nickname...\" before connecting\n");
    printf("    text               send to the current channel\n");
    printf("    /join #channel     join a channel\n");
    printf("    /part [#channel]   leave a channel\n");
    printf("    /msg nick text     private message\n");
    printf("    /me action         send an action\n");
    printf("    /nick newnick      change nickname\n");
    printf("    /topic [text]      view or set channel topic\n");
    printf("    /names [channel]   list channel users\n");
    printf("    /whois nick        show user information\n");
    printf("    /list [pattern]    list server channels\n");
    printf("    /invite nick [ch]  invite a user\n");
    printf("    /channels          list joined channels\n");
    printf("    /server host [port]  switch server\n");
    printf("    /raw LINE          send a raw IRC line\n");
    printf("    /menu              back to the main menu\n");
    printf("    /quit [message]    disconnect, back to the main menu\n\n");
    printf("  Wii Remote: UP/DOWN scroll, LEFT/RIGHT change channel, A reconnect.\n");
    printf("  HOME opens the menu: on-screen keyboard, main menu, exit.\n\n");
    printf("  Config file: sd:/apps/wiirc/wiirc.cfg\n");
    printf("  Note: connections are plain text (no TLS/SSL).\n\n");
    printf("  " C_DIM "Press A, B or HOME to go back." C_RESET "\n");
}

/* ----- HOME popup ----- */

static int popup_build(void)
{
    int n = 0;
    popup_ids[n++] = 0;                              /* Resume */
    popup_ids[n++] = 1;                              /* On-screen keyboard */
    if (popup_return != ST_MENU) popup_ids[n++] = 2; /* Main menu */
    popup_ids[n++] = 3;                              /* Exit */
    return n;
}

static const char *popup_label(int id)
{
    switch (id) {
    case 0: return "Resume";
    case 1: return "On-screen keyboard";
    case 2: return popup_return == ST_CHAT ? "Disconnect and go to main menu" : "Main menu";
    default: return "Exit to Homebrew Channel";
    }
}

static void draw_popup(void)
{
    printf("\x1b[1;1H\n\n");
    printf(C_TITLE
           "        +----------------------------------+\n"
           "        |              w i i r c            |\n"
           "        |               menu               |\n"
           "        +----------------------------------+\n" C_RESET "\n");

    if (sock >= 0)
        printf("        " C_OK "Connected" C_RESET " to %-.40s:%d as %-.20s\n\n", active.host, active.port, cur_nick);
    else
        printf("        " C_DIM "Not connected" C_RESET "\n\n");

    int n = popup_build();
    for (int i = 0; i < n; i++) {
        if (i == popup_sel)
            printf(C_SEL "        > %-32.32s" C_RESET "\n", popup_label(popup_ids[i]));
        else
            printf("          %-32.32s\n", popup_label(popup_ids[i]));
    }

    printf("\n        " C_DIM "UP/DOWN: select   A: choose   B/HOME: resume" C_RESET "\n");
    if (popup_msg[0]) printf("\n        " C_ERR "%-.60s" C_RESET "\n", popup_msg);
}

/* ----- on-screen keyboard ----- */

static void draw_osk(void)
{
    int top = con_rows - OSK_H + 1;
    int w = con_cols - 1;

    printf("\x1b[%d;1H" C_TITLE "%-*.*s" C_RESET, top, w, w, " --- On-screen keyboard ---");

    for (int r = 0; r < 4; r++) {
        printf("\x1b[%d;1H  ", top + 1 + r);
        for (int c = 0; c < 10; c++) {
            char ch = osk_layers[osk_layer][r][c];
            if (r == osk_row && c == osk_col) printf(C_SEL "[%c]" C_RESET " ", ch);
            else                              printf(" %c  ", ch);
        }
        printf("%*s", w - 42 > 0 ? w - 42 : 0, "");
    }

    const char *lbl[6] = {
        osk_layer == 1 ? "SHIFT" : "Shift",
        osk_layer == 2 ? "abc" : "#+=",
        "Space", "Del", "Enter", "Close"
    };
    printf("\x1b[%d;1H  ", top + 5);
    int used = 2;
    for (int i = 0; i < 6; i++) {
        if (osk_row == 4 && osk_col == i) printf(C_SEL "[%s]" C_RESET " ", lbl[i]);
        else                              printf(" %s  ", lbl[i]);
        used += (int)strlen(lbl[i]) + 3;
    }
    printf("%*s", w - used > 0 ? w - used : 0, "");

    printf("\x1b[%d;1H" C_DIM "%-*.*s" C_RESET, top + 6, w, w,
           " D-pad:move A:type B/HOME:close 1:Del 2:Space +:Enter");
}

static void redraw(void)
{
    if (need_clear) {
        printf("\x1b[2J\x1b[1;1H");
        need_clear = 0;
    }
    switch (state) {
        case ST_MENU:  draw_menu();  break;
        case ST_FORM:  draw_form();  break;
        case ST_HELP:  draw_help();  break;
        case ST_CHAT:  draw_chat();  break;
        case ST_POPUP: draw_popup(); break;
        case ST_OSK:
            if (osk_return == ST_CHAT) draw_chat();
            else                       draw_form();
            draw_osk();
            break;
    }
    dirty = 0;
}

/* ---------- config ---------- */

static void trim(char *s)
{
    char *p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = 0;
}

static void strip_inline_comment(char *s)
{
    char *p = s;
    while (*p) {
        if (*p == '#' && (p == s || isspace((unsigned char)p[-1])))
            break;
        p++;
    }
    *p = 0;
    trim(s);
}

static void add_server(const char *name, const char *host, int port, const char *channel)
{
    if (nservers >= MAX_SERVERS) return;
    server_t *s = &servers[nservers++];
    memset(s, 0, sizeof(*s));
    strncpy(s->name, name, CFG_LEN - 1);
    strncpy(s->host, host, CFG_LEN - 1);
    s->port = port;
    strncpy(s->channel, channel, CFG_LEN - 1);
}

static void set_defaults(void)
{
    snprintf(g_nick, sizeof(g_nick), "WiiGuest%04d", rand() % 9000 + 1000);
    strcpy(g_user, "wiirc");
    strcpy(g_real, "wiirc on Nintendo Wii");
}

static void add_default_servers(void)
{
    add_server("Libera.Chat", "irc.libera.chat", 6667, "#wii");
    add_server("OFTC",        "irc.oftc.net",    6667, "");
    add_server("Rizon",       "irc.rizon.net",   6667, "");
}

static int load_config(void)
{
    static const char *paths[] = {
        "sd:/apps/wiirc/wiirc.cfg",
        "usb:/apps/wiirc/wiirc.cfg",
        "fat:/apps/wiirc/wiirc.cfg",
    };
    FILE *f = NULL;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]) && !f; i++)
        f = fopen(paths[i], "r");
    if (!f) return 0;

    server_t *cur = NULL;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        trim(line);
        if (!line[0] || line[0] == '#' || line[0] == ';') continue;

        if (!strcasecmp(line, "[server]")) {
            if (nservers < MAX_SERVERS) {
                cur = &servers[nservers++];
                memset(cur, 0, sizeof(*cur));
                cur->port = 6667;
                strcpy(cur->name, "Server");
            } else {
                cur = NULL;
            }
            continue;
        }

        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        trim(key); trim(val);
        strip_inline_comment(val);
        if (!*val) continue;

        if (cur) {
            if      (!strcmp(key, "name"))     strncpy(cur->name, val, CFG_LEN - 1);
            else if (!strcmp(key, "host"))     strncpy(cur->host, val, CFG_LEN - 1);
            else if (!strcmp(key, "port"))     cur->port = atoi(val);
            else if (!strcmp(key, "channel"))  strncpy(cur->channel, val, CFG_LEN - 1);
            else if (!strcmp(key, "password")) strncpy(cur->password, val, CFG_LEN - 1);
        } else {
            if      (!strcmp(key, "nick") && val[0]) strncpy(g_nick, val, CFG_LEN - 1);
            else if (!strcmp(key, "user"))     strncpy(g_user, val, CFG_LEN - 1);
            else if (!strcmp(key, "realname")) strncpy(g_real, val, CFG_LEN - 1);
        }
    }
    fclose(f);

    /* drop entries without a host, fix ports */
    int j = 0;
    for (int i = 0; i < nservers; i++) {
        if (!servers[i].host[0]) continue;
        if (servers[i].port <= 0 || servers[i].port > 65535) servers[i].port = 6667;
        if (j != i) servers[j] = servers[i];
        j++;
    }
    nservers = j;
    return 1;
}

/* ---------- network ---------- */

static int net_start(void)
{
    char ip[16], mask[16], gw[16];
    s32 ret;

    addline("Initializing network...");
    redraw();
    while ((ret = net_init()) == -EAGAIN)
        usleep(100 * 1000);
    if (ret < 0) {
        addline("net_init failed: %d", (int)ret);
        return -1;
    }
    if (if_config(ip, mask, gw, TRUE, 20) < 0) {
        addline("DHCP configuration failed");
        return -1;
    }
    addline("Wii IP address: %s", ip);
    return 0;
}

static void send_irc(const char *fmt, ...)
{
    if (sock < 0) return;
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 3) n = sizeof(buf) - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';

    int sent = 0;
    while (sent < n) {
        s32 r = net_send(sock, buf + sent, n - sent, 0);
        if (r < 0) {
            if (r == -EAGAIN) { usleep(1000); continue; }
            addline("Send error: %d", (int)r);
            net_close(sock);
            sock = -1;
            registered = 0;
            return;
        }
        if (r == 0) {
            addline("Send connection closed by peer");
            net_close(sock);
            sock = -1;
            registered = 0;
            return;
        }
        sent += r;
    }
}

static void disconnect_server(const char *why)
{
    if (sock >= 0) {
        net_close(sock);
        sock = -1;
    }
    registered = 0;
    rlen = 0;
    if (why) addline("*** %s", why);
    reconnect_at = time(NULL) + 10;
    dirty = 1;
}

static int connect_server(void)
{
    if (sock >= 0) return 0;

    addline("Resolving %s...", active.host);
    redraw();
    struct hostent *he = net_gethostbyname(active.host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
        addline("DNS lookup failed for %s", active.host);
        reconnect_at = time(NULL) + 10;
        return -1;
    }

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(active.port);
    memcpy(&sa.sin_addr, he->h_addr_list[0], he->h_length);

    s32 s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (s < 0) {
        addline("socket() failed: %d", (int)s);
        reconnect_at = time(NULL) + 10;
        return -1;
    }

    addline("Connecting to %s:%d...", active.host, active.port);
    redraw();
    s32 r = net_connect(s, (struct sockaddr *)&sa, sizeof(sa));
    if (r < 0) {
        addline("connect() failed: %d", (int)r);
        net_close(s);
        reconnect_at = time(NULL) + 10;
        return -1;
    }

    sock = s;
    reconnect_at = 0;
    rlen = 0;
    registered = 0;
    snprintf(cur_nick, sizeof(cur_nick), "%.*s", CFG_LEN - 1, g_nick);
    cur_nick[CFG_LEN - 1] = 0;
    cur_chan[0] = 0;

    if (active.password[0]) send_irc("PASS %s", active.password);
    send_irc("NICK %s", cur_nick);
    send_irc("USER %s 0 * :%s", g_user, g_real);
    addline("Connected, registering...");
    return 0;
}

/* ---------- IRC parsing ---------- */

static void nick_from_prefix(const char *prefix, char *out, size_t outlen)
{
    size_t i = 0;
    if (prefix) {
        while (prefix[i] && prefix[i] != '!' && i < outlen - 1) {
            out[i] = prefix[i];
            i++;
        }
    }
    out[i] = 0;
}

static int is_channel(const char *s)
{
    return s[0] == '#' || s[0] == '&' || s[0] == '+' || s[0] == '!';
}

static void add_channel(const char *channel);
static void remove_channel(const char *channel);

static void handle_line(char *line)
{
    char *prefix = NULL, *cmd, *params;
    char *trailing = (char *)"";

    if (*line == ':') {
        prefix = line + 1;
        char *sp = strchr(line, ' ');
        if (!sp) return;
        *sp = 0;
        line = sp + 1;
    }
    while (*line == ' ') line++;
    if (!*line) return;

    cmd = line;
    char *sp = strchr(line, ' ');
    if (sp) { *sp = 0; params = sp + 1; }
    else    { params = line + strlen(line); }

    if (params[0] == ':') {
        trailing = params + 1;
        params = (char *)"";
    } else {
        char *t = strstr(params, " :");
        if (t) { *t = 0; trailing = t + 2; }
    }

    char nick[64];
    nick_from_prefix(prefix, nick, sizeof(nick));

    if (!strcmp(cmd, "PING")) {
        send_irc("PONG :%s", trailing[0] ? trailing : params);
    }
    else if (!strcmp(cmd, "PRIVMSG")) {
        char target[CFG_LEN];
        target[0] = 0;
        sscanf(params, "%95s", target);
        if (!strncmp(trailing, "\x01" "ACTION ", 8)) {
            char *msg = trailing + 8;
            size_t l = strlen(msg);
            if (l && msg[l - 1] == 1) msg[l - 1] = 0;
            if (is_channel(target)) addline("[%s] * %s %s", target, nick, msg);
            else                    addline("[PM] * %s %s", nick, msg);
        } else if (trailing[0] == 1) {
            if (!strncmp(trailing, "\x01VERSION", 8))
                send_irc("NOTICE %s :\x01VERSION wiirc 1.1 (Nintendo Wii)\x01", nick);
            else if (!strncmp(trailing, "\x01PING ", 6)) {
                char *ping = trailing + 6;
                size_t l = strlen(ping);
                if (l && ping[l - 1] == 1) ping[l - 1] = 0;
                send_irc("NOTICE %s :\x01PING %s\x01", nick, ping);
            } else if (!strncmp(trailing, "\x01TIME", 6)) {
                time_t now = time(NULL);
                char *stamp = ctime(&now);
                if (stamp) {
                    size_t l = strlen(stamp);
                    if (l && stamp[l - 1] == '\n') stamp[l - 1] = 0;
                    send_irc("NOTICE %s :\x01TIME %s\x01", nick, stamp);
                }
            }
        } else {
            if (is_channel(target)) addline("[%s] <%s> %s", target, nick, trailing);
            else                    addline("[PM] <%s> %s", nick, trailing);
        }
    }
    else if (!strcmp(cmd, "NOTICE")) {
        addline("-%s- %s", nick[0] ? nick : "server", trailing);
    }
    else if (!strcmp(cmd, "JOIN")) {
        const char *ch = trailing[0] ? trailing : params;
        if (!strcmp(nick, cur_nick)) {
            add_channel(ch);
            addline("*** You joined %s", ch);
        } else {
            addline("[%s] --> %s joined", ch, nick);
        }
    }
    else if (!strcmp(cmd, "PART")) {
        const char *ch = params;
        if (!strcmp(nick, cur_nick)) {
            addline("*** You left %s", ch);
            remove_channel(ch);
        } else {
            addline("[%s] <-- %s left %s", ch, nick, trailing);
        }
    }
    else if (!strcmp(cmd, "QUIT")) {
        addline("*** %s quit (%s)", nick, trailing);
    }
    else if (!strcmp(cmd, "NICK")) {
        const char *newnick = trailing[0] ? trailing : params;
        if (!strcmp(nick, cur_nick)) {
            strncpy(cur_nick, newnick, CFG_LEN - 1);
            cur_nick[CFG_LEN - 1] = 0;
            addline("*** You are now known as %s", newnick);
        } else {
            addline("*** %s is now known as %s", nick, newnick);
        }
    }
    else if (!strcmp(cmd, "KICK")) {
        addline("*** %s was kicked: %s", params, trailing);
    }
    else if (!strcmp(cmd, "TOPIC")) {
        addline("[%s] %s changed the topic: %s", params, nick, trailing);
    }
    else if (!strcmp(cmd, "ERROR")) {
        addline("ERROR: %s", trailing);
    }
    else if (!strcmp(cmd, "001")) {
        registered = 1;
        addline("%s", trailing);
        if (active.channel[0]) send_irc("JOIN %s", active.channel);
    }
    else if (!strcmp(cmd, "433")) {
        size_t l = strlen(cur_nick);
        if (l < CFG_LEN - 2) {
            cur_nick[l] = '_';
            cur_nick[l + 1] = 0;
        }
        addline("*** Nickname in use, trying %s", cur_nick);
        send_irc("NICK %s", cur_nick);
    }
    else if (!strcmp(cmd, "332")) {
        addline("*** Topic: %s", trailing);
    }
    else if (!strcmp(cmd, "353")) {
        addline("*** Users: %s", trailing);
    }
    else if (isdigit((unsigned char)cmd[0])) {
        const char *p = strchr(params, ' ');
        p = p ? p + 1 : params;
        if (*p) addline("%s %s", p, trailing);
        else    addline("%s", trailing);
    }
}

static void pump_network(void)
{
    if (sock < 0) return;

    struct pollsd p;
    p.socket = sock;
    p.events = POLLIN;
    p.revents = 0;

    s32 r = net_poll(&p, 1, 0);
    if (r > 0 && (p.revents & (POLLIN | POLLHUP | POLLERR))) {
        if (rlen >= RBUF_LEN - 1) rlen = 0;
        s32 n = net_recv(sock, rbuf + rlen, RBUF_LEN - 1 - rlen, 0);
        if (n == 0) {
            disconnect_server("Connection closed by server");
            return;
        } else if (n < 0) {
            if (n != -EAGAIN) {
                char msg[64];
                snprintf(msg, sizeof(msg), "Network error (%d)", (int)n);
                disconnect_server(msg);
            }
            return;
        }
        rlen += n;
        rbuf[rlen] = 0;

        char *start = rbuf;
        char *nl;
        while ((nl = memchr(start, '\n', rbuf + rlen - start)) != NULL) {
            *nl = 0;
            if (nl > start && nl[-1] == '\r') nl[-1] = 0;
            if (*start) handle_line(start);
            start = nl + 1;
        }
        int rest = rbuf + rlen - start;
        if (rest > 0 && start != rbuf) memmove(rbuf, start, rest);
        rlen = rest;
    }
}

/* ---------- sessions ---------- */

static void clear_channels(void)
{
    joined_count = 0;
    current_channel = -1;
    cur_chan[0] = 0;
}

static void add_channel(const char *channel)
{
    if (!channel || !channel[0]) return;
    for (int i = 0; i < joined_count; i++)
        if (!strcasecmp(joined_channels[i], channel)) {
            current_channel = i;
            strncpy(cur_chan, joined_channels[i], sizeof(cur_chan) - 1);
            cur_chan[sizeof(cur_chan) - 1] = 0;
            dirty = 1;
            return;
        }
    if (joined_count < MAX_CHANNELS) {
        strncpy(joined_channels[joined_count], channel, CFG_LEN - 1);
        joined_channels[joined_count][CFG_LEN - 1] = 0;
        current_channel = joined_count++;
    } else {
        current_channel = 0;
    }
    strncpy(cur_chan, joined_channels[current_channel], sizeof(cur_chan) - 1);
    cur_chan[sizeof(cur_chan) - 1] = 0;
    dirty = 1;
}

static void remove_channel(const char *channel)
{
    for (int i = 0; i < joined_count; i++) {
        if (strcasecmp(joined_channels[i], channel)) continue;
        for (int j = i; j + 1 < joined_count; j++)
            strcpy(joined_channels[j], joined_channels[j + 1]);
        joined_count--;
        if (joined_count == 0) {
            current_channel = -1;
            cur_chan[0] = 0;
        } else {
            if (current_channel >= joined_count) current_channel = joined_count - 1;
            if (i == current_channel || current_channel < 0)
                current_channel = i < joined_count ? i : joined_count - 1;
            strncpy(cur_chan, joined_channels[current_channel], sizeof(cur_chan) - 1);
            cur_chan[sizeof(cur_chan) - 1] = 0;
        }
        dirty = 1;
        return;
    }
}

static void cycle_channel(int delta)
{
    if (joined_count == 0) return;
    current_channel = (current_channel + delta + joined_count) % joined_count;
    strncpy(cur_chan, joined_channels[current_channel], sizeof(cur_chan) - 1);
    cur_chan[sizeof(cur_chan) - 1] = 0;
    dirty = 1;
}

static void start_session(const server_t *s)
{
    active = *s;
    log_head = log_count = scroll_off = 0;
    input_len = 0;
    input[0] = 0;
    clear_channels();
    snprintf(cur_nick, sizeof(cur_nick), "%.*s", CFG_LEN - 1, g_nick);
    menu_msg[0] = 0;

    set_state(ST_CHAT);
    addline("*** %s (%s:%d)", active.name[0] ? active.name : "Custom server", active.host, active.port);
    redraw();

    if (!net_ready) {
        if (net_start() == 0) {
            net_ready = 1;
        } else {
            addline("Press HOME and choose \"Main menu\" to go back.");
            return;
        }
    }
    connect_server();
}

static void leave_chat(const char *quit_msg)
{
    if (sock >= 0) {
        send_irc("QUIT :%s", quit_msg ? quit_msg : "wiirc");
        usleep(150 * 1000);
    }
    disconnect_server(NULL);
    want_menu = 0;
    set_state(ST_MENU);
}

/* ---------- chat commands ---------- */

static void history_add(const char *line)
{
    if (!line || !line[0]) return;
    if (history_count > 0) {
        int last = history_count - 1;
        if (!strcmp(command_history[last], line)) return;
    }
    if (history_count < HIST_LEN) {
        strncpy(command_history[history_count++], line, HIST_LINE - 1);
        command_history[history_count - 1][HIST_LINE - 1] = 0;
    } else {
        memmove(command_history[0], command_history[1], sizeof(command_history) - sizeof(command_history[0]));
        strncpy(command_history[HIST_LEN - 1], line, HIST_LINE - 1);
        command_history[HIST_LEN - 1][HIST_LINE - 1] = 0;
    }
}

static void history_replace(int index)
{
    if (index < 0 || index >= history_count) return;
    strncpy(input, command_history[index], INPUT_LEN - 1);
    input[INPUT_LEN - 1] = 0;
    input_len = (int)strlen(input);
}

static void tab_complete(void)
{
    static const char *commands[] = {
        "/join ", "/part ", "/msg ", "/me ", "/nick ", "/server ", "/raw ",
        "/topic ", "/names ", "/whois ", "/list ", "/invite ", "/menu ",
        "/quit ", "/help ", "/channels "
    };
    if (input_len == 0) return;
    if (input[0] == '/') {
        for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
            if (!strncasecmp(commands[i], input, input_len))
                if (strlen(commands[i]) > (size_t)input_len) {
                    strncpy(input, commands[i], INPUT_LEN - 1);
                    input[INPUT_LEN - 1] = 0;
                    input_len = (int)strlen(input);
                    dirty = 1;
                    return;
                }
        }
    }
}

static void handle_input_line(char *line)
{
    if (!line[0]) return;

    if (line[0] != '/') {
        if (sock < 0) { addline("*** Not connected (press A to reconnect)"); return; }
        if (!cur_chan[0]) { addline("*** No channel yet: use /join #channel"); return; }
        send_irc("PRIVMSG %s :%s", cur_chan, line);
        addline("[%s] <%s> %s", cur_chan, cur_nick, line);
        return;
    }

    char *cmd = line + 1;
    char *arg = strchr(cmd, ' ');
    if (arg) { *arg++ = 0; while (*arg == ' ') arg++; }
    else     { arg = (char *)""; }

    if (!strcasecmp(cmd, "join") || !strcasecmp(cmd, "j")) {
        if (!*arg) { addline("Usage: /join #channel"); return; }
        send_irc("JOIN %s", arg);
    }
    else if (!strcasecmp(cmd, "part") || !strcasecmp(cmd, "leave")) {
        const char *ch = *arg ? arg : cur_chan;
        if (!*ch) { addline("No channel to leave"); return; }
        send_irc("PART %s", ch);
    }
    else if (!strcasecmp(cmd, "msg") || !strcasecmp(cmd, "query")) {
        char *txt = strchr(arg, ' ');
        if (!*arg || !txt) { addline("Usage: /msg nick text"); return; }
        *txt++ = 0;
        send_irc("PRIVMSG %s :%s", arg, txt);
        addline("[PM -> %s] <%s> %s", arg, cur_nick, txt);
    }
    else if (!strcasecmp(cmd, "me")) {
        if (!cur_chan[0]) { addline("No channel"); return; }
        send_irc("PRIVMSG %s :\x01" "ACTION %s\x01", cur_chan, arg);
        addline("[%s] * %s %s", cur_chan, cur_nick, arg);
    }
    else if (!strcasecmp(cmd, "nick")) {
        if (!*arg) { addline("Usage: /nick newnick"); return; }
        strncpy(g_nick, arg, CFG_LEN - 1);
        g_nick[CFG_LEN - 1] = 0;
        send_irc("NICK %s", arg);
    }
    else if (!strcasecmp(cmd, "topic")) {
        if (!cur_chan[0]) { addline("No channel"); return; }
        if (*arg) send_irc("TOPIC %s :%s", cur_chan, arg);
        else send_irc("TOPIC %s", cur_chan);
    }
    else if (!strcasecmp(cmd, "names")) {
        send_irc("NAMES %s", *arg ? arg : cur_chan);
    }
    else if (!strcasecmp(cmd, "whois")) {
        if (!*arg) { addline("Usage: /whois nick"); return; }
        send_irc("WHOIS %s", arg);
    }
    else if (!strcasecmp(cmd, "list")) {
        send_irc("LIST%s%s", *arg ? " " : "", arg);
    }
    else if (!strcasecmp(cmd, "invite")) {
        char *channel = strchr(arg, ' ');
        if (!channel) { addline("Usage: /invite nick [#channel]"); return; }
        *channel++ = 0;
        if (!*channel) channel = cur_chan;
        send_irc("INVITE %s %s", arg, channel);
    }
    else if (!strcasecmp(cmd, "channels")) {
        if (joined_count == 0) { addline("No joined channels"); return; }
        for (int i = 0; i < joined_count; i++)
            addline("%s %s", i == current_channel ? ">" : "-", joined_channels[i]);
    }
    else if (!strcasecmp(cmd, "raw") || !strcasecmp(cmd, "quote")) {
        send_irc("%s", arg);
    }
    else if (!strcasecmp(cmd, "server")) {
        char host[CFG_LEN];
        int port = 6667;
        if (sscanf(arg, "%95s %d", host, &port) < 1) { addline("Usage: /server host [port]"); return; }
        disconnect_server("Switching server");
        snprintf(active.host, sizeof(active.host), "%.*s", CFG_LEN - 1, host);
        snprintf(active.name, sizeof(active.name), "%.*s", CFG_LEN - 1, host);
        active.port = port;
        active.channel[0] = 0;
        connect_server();
    }
    else if (!strcasecmp(cmd, "menu")) {
        want_menu = 1;
    }
    else if (!strcasecmp(cmd, "quit") || !strcasecmp(cmd, "exit")) {
        if (sock >= 0) send_irc("QUIT :%s", *arg ? arg : "wiirc");
        want_menu = 1;
    }
    else if (!strcasecmp(cmd, "help") || !strcasecmp(cmd, "?")) {
        addline("/join /part /msg /me /nick /topic /names /whois /list");
        addline("/invite /server /raw /channels /menu /quit");
    }
    else {
        addline("Unknown command: /%s (try /help)", cmd);
    }
}

/* ---------- home menu / form logic ---------- */

static void open_form(void)
{
    nick_only_form = 0;
    form[0][0] = 0;
    strcpy(form[1], "6667");
    strcpy(form[2], g_nick);
    form[3][0] = 0;
    form_sel = 0;
    menu_msg[0] = 0;
    set_state(ST_FORM);
}

static void open_nick_form(void)
{
    nick_only_form = 1;
    strcpy(form[2], g_nick);
    form_sel = 2;
    menu_msg[0] = 0;
    set_state(ST_FORM);
}

static void form_connect(void)
{
    if (nick_only_form) {
        if (!form[2][0]) {
            strcpy(menu_msg, "Enter a nickname to continue.");
            form_sel = 2;
            dirty = 1;
            return;
        }
        strcpy(g_nick, form[2]);
        nick_only_form = 0;
        menu_msg[0] = 0;
        set_state(ST_MENU);
        return;
    }

    if (!form[0][0]) {
        strcpy(menu_msg, "Enter a host name or IP address.");
        form_sel = 0;
        dirty = 1;
        return;
    }
    int port = atoi(form[1]);
    if (port <= 0 || port > 65535) {
        strcpy(menu_msg, "Port must be between 1 and 65535.");
        form_sel = 1;
        dirty = 1;
        return;
    }
    if (form[2][0]) {
        strcpy(g_nick, form[2]);
    } else if (!g_nick[0]) {
        strcpy(menu_msg, "Choose a nickname before connecting.");
        form_sel = 2;
        dirty = 1;
        return;
    }
    server_t s;
    memset(&s, 0, sizeof(s));
    snprintf(s.name, sizeof(s.name), "%.*s", CFG_LEN - 1, form[0]);
    snprintf(s.host, sizeof(s.host), "%.*s", CFG_LEN - 1, form[0]);
    s.port = port;
    snprintf(s.channel, sizeof(s.channel), "%.*s", CFG_LEN - 1, form[3]);
    start_session(&s);
}

static void menu_activate(void)
{
    if (menu_sel < nservers) {
        if (!g_nick[0]) {
            open_nick_form();
            return;
        }
        start_session(&servers[menu_sel]);
    } else if (menu_sel == nservers) {
        open_form();
    } else if (menu_sel == nservers + 1) {
        open_nick_form();
    } else if (menu_sel == nservers + 2) {
        set_state(ST_HELP);
    } else {
        running = 0;
    }
}

static void menu_move(int delta)
{
    int c = menu_count();
    menu_sel = (menu_sel + delta + c) % c;
    menu_msg[0] = 0;
    dirty = 1;
}

/* ---------- HOME popup logic ---------- */

static void open_popup(void)
{
    popup_return = state;
    popup_sel = 0;
    popup_msg[0] = 0;
    set_state(ST_POPUP);
}

static void popup_move(int delta)
{
    int n = popup_build();
    popup_sel = (popup_sel + delta + n) % n;
    popup_msg[0] = 0;
    dirty = 1;
}

static void popup_activate(void)
{
    int n = popup_build();
    if (popup_sel >= n) popup_sel = 0;

    switch (popup_ids[popup_sel]) {
    case 0:                                   /* Resume */
        set_state(popup_return);
        break;
    case 1:                                   /* On-screen keyboard */
        if (popup_return == ST_CHAT || popup_return == ST_FORM) {
            osk_return = popup_return;
            osk_row = 1;
            osk_col = 0;
            osk_layer = 0;
            set_state(ST_OSK);
        } else {
            snprintf(popup_msg, sizeof(popup_msg), "Open a chat or the custom server form first.");
            dirty = 1;
        }
        break;
    case 2:                                   /* Main menu */
        if (popup_return == ST_CHAT) leave_chat("wiirc");
        else set_state(ST_MENU);
        break;
    default:                                  /* Exit */
        running = 0;
        break;
    }
}

/* ---------- on-screen keyboard logic ---------- */

static int osk_cols(int row) { return row == 4 ? 6 : 10; }

static void osk_move(int dr, int dc)
{
    if (dr) {
        int old = osk_cols(osk_row);
        osk_row = (osk_row + dr + 5) % 5;
        int nw = osk_cols(osk_row);
        osk_col = osk_col * nw / old;
        if (osk_col >= nw) osk_col = nw - 1;
    }
    if (dc) {
        int n = osk_cols(osk_row);
        osk_col = (osk_col + dc + n) % n;
    }
    dirty = 1;
}

static void close_osk(void)
{
    set_state(osk_return);
}

/* feed a key to the screen underneath the keyboard */
static void osk_send(u16 sym)
{
    state_t t = osk_return;
    state = t;
    on_key(sym);
    if (state == t) state = ST_OSK;   /* still on the same screen: keep the keyboard open */
    dirty = 1;
}

static void osk_press(void)
{
    if (osk_row < 4) {
        osk_send((u16)(unsigned char)osk_layers[osk_layer][osk_row][osk_col]);
        return;
    }
    switch (osk_col) {
    case 0: osk_layer = (osk_layer == 1) ? 0 : 1; dirty = 1; break;
    case 1: osk_layer = (osk_layer == 2) ? 0 : 2; dirty = 1; break;
    case 2: osk_send(' ');  break;
    case 3: osk_send(0x08); break;
    case 4: osk_send(0x0D); break;
    default: close_osk();   break;
    }
}

/* ---------- input ---------- */

static void key_text(char *buf, int maxlen, u16 sym)
{
    int len = (int)strlen(buf);
    if (sym == 0x08 || sym == 0x7F) {
        if (len > 0) buf[len - 1] = 0;
        dirty = 1;
    } else if (sym >= 32 && sym < 127 && len < maxlen - 1) {
        buf[len] = (char)sym;
        buf[len + 1] = 0;
        dirty = 1;
    }
}

static void on_key(u16 sym)
{
    switch (state) {
    case ST_MENU:
        if (sym == 0x0D || sym == 0x0A) menu_activate();
        else if (sym >= '1' && sym <= '9') {
            int idx = sym - '1';
            if (idx < menu_count()) { menu_sel = idx; menu_msg[0] = 0; dirty = 1; }
        }
        else if (sym == 'j') menu_move(1);
        else if (sym == 'k') menu_move(-1);
        break;

    case ST_FORM:
        if (sym == 0x1B) {
            menu_msg[0] = 0;
            nick_only_form = 0;
            set_state(ST_MENU);
        }
        else if (nick_only_form && (sym == 0x09 || sym == 0x0D || sym == 0x0A)) {
            if (form_sel == 4) {
                if (sym == 0x09) { form_sel = 2; dirty = 1; }
                else form_connect();
            } else {
                form_sel = 4;
                dirty = 1;
            }
        }
        else if (sym == 0x09) { form_sel = (form_sel + 1) % 5; dirty = 1; }
        else if (sym == 0x0D || sym == 0x0A) {
            if (form_sel == 4) form_connect();
            else { form_sel++; dirty = 1; }
        }
        else if (nick_only_form && form_sel == 2) {
            key_text(form[2], CFG_LEN, sym);
        }
        else if (!nick_only_form && form_sel < 4) {
            key_text(form[form_sel], CFG_LEN, sym);
        }
        break;

    case ST_HELP:
        if (sym == 0x1B || sym == 0x0D || sym == 0x0A) set_state(ST_MENU);
        break;

    case ST_CHAT:
        if (sym == 0x0D || sym == 0x0A) {
            input[input_len] = 0;
            char copy[INPUT_LEN];
            strcpy(copy, input);
            history_add(copy);
            history_view = history_count;
            input_len = 0;
            input[0] = 0;
            scroll_off = 0;
            handle_input_line(copy);
            dirty = 1;
        } else if (sym == 0x09) {
            tab_complete();
        } else if (sym == 0x10) {
            if (history_count == 0) break;
            if (history_view == history_count) {
                history_draft[0] = 0;
                strncpy(history_draft, input, INPUT_LEN - 1);
                history_draft[INPUT_LEN - 1] = 0;
            }
            if (history_view > 0) history_view--;
            history_replace(history_view);
            dirty = 1;
        } else if (sym == 0x0E) {
            if (history_view >= 0 && history_view < history_count) {
                history_view++;
                if (history_view == history_count) {
                    strncpy(input, history_draft, INPUT_LEN - 1);
                    input[INPUT_LEN - 1] = 0;
                    input_len = (int)strlen(input);
                } else {
                    history_replace(history_view);
                }
                dirty = 1;
            }
        } else if (sym == 0x08 || sym == 0x7F) {
            if (input_len > 0) input[--input_len] = 0;
            dirty = 1;
        } else if (sym >= 32 && sym < 127) {
            if (input_len < INPUT_LEN - 1) {
                input[input_len++] = (char)sym;
                input[input_len] = 0;
                dirty = 1;
            }
        }
        break;

    case ST_POPUP: {
        int n = popup_build();
        if (sym == 0x1B) set_state(popup_return);
        else if (sym == 0x0D || sym == 0x0A) popup_activate();
        else if (sym == 'j') popup_move(1);
        else if (sym == 'k') popup_move(-1);
        else if (sym >= '1' && sym < '1' + n) { popup_sel = sym - '1'; popup_msg[0] = 0; dirty = 1; }
        break;
    }

    case ST_OSK:
        /* a physical keyboard still works while the on-screen one is open */
        if (sym == 0x1B) close_osk();
        else osk_send(sym);
        break;
    }
}

static void pump_keyboard(void)
{
    if (!kbd_ok) return;
    keyboard_event ke;
    while (KEYBOARD_GetEvent(&ke)) {
        if (ke.type != KEYBOARD_PRESSED) continue;
        on_key(ke.symbol);
    }
}

static void on_pad(u32 down, u32 held)
{
    switch (state) {
    case ST_MENU:
        if (down & WPAD_BUTTON_HOME)      open_popup();
        else if (down & WPAD_BUTTON_UP)   menu_move(-1);
        else if (down & WPAD_BUTTON_DOWN) menu_move(1);
        else if (down & WPAD_BUTTON_A)    menu_activate();
        break;

    case ST_FORM:
        if (down & WPAD_BUTTON_HOME)      open_popup();
        else if (nick_only_form && (down & (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN))) {
            form_sel = (form_sel == 2) ? 4 : 2;
            dirty = 1;
        }
        else if (down & WPAD_BUTTON_UP)   { form_sel = (form_sel + 4) % 5; dirty = 1; }
        else if (down & WPAD_BUTTON_DOWN) { form_sel = (form_sel + 1) % 5; dirty = 1; }
        else if (down & WPAD_BUTTON_A) {
            if (nick_only_form && form_sel == 2) form_sel = 4;
            else form_connect();
            dirty = 1;
        }
        else if (down & WPAD_BUTTON_B) {
            menu_msg[0] = 0;
            nick_only_form = 0;
            set_state(ST_MENU);
        }
        break;

    case ST_HELP:
        if (down & WPAD_BUTTON_HOME)      open_popup();
        else if (down & (WPAD_BUTTON_A | WPAD_BUTTON_B)) set_state(ST_MENU);
        break;

    case ST_CHAT:
        if (down & WPAD_BUTTON_HOME) { open_popup(); break; }
        if ((down & WPAD_BUTTON_UP)   || (held & WPAD_BUTTON_PLUS))  { scroll_off += 3; dirty = 1; }
        if ((down & WPAD_BUTTON_DOWN) || (held & WPAD_BUTTON_MINUS)) { scroll_off -= 3; dirty = 1; }
        if (down & WPAD_BUTTON_LEFT) cycle_channel(-1);
        if (down & WPAD_BUTTON_RIGHT) cycle_channel(1);
        if ((down & WPAD_BUTTON_A) && sock < 0 && net_ready) connect_server();
        break;

    case ST_POPUP:
        if (down & (WPAD_BUTTON_HOME | WPAD_BUTTON_B)) set_state(popup_return);
        else if (down & WPAD_BUTTON_UP)   popup_move(-1);
        else if (down & WPAD_BUTTON_DOWN) popup_move(1);
        else if (down & WPAD_BUTTON_A)    popup_activate();
        break;

    case ST_OSK:
        if (down & (WPAD_BUTTON_HOME | WPAD_BUTTON_B)) close_osk();
        else if (down & WPAD_BUTTON_UP)    osk_move(-1, 0);
        else if (down & WPAD_BUTTON_DOWN)  osk_move(1, 0);
        else if (down & WPAD_BUTTON_LEFT)  osk_move(0, -1);
        else if (down & WPAD_BUTTON_RIGHT) osk_move(0, 1);
        else if (down & WPAD_BUTTON_A)     osk_press();
        else if (down & WPAD_BUTTON_1)     osk_send(0x08);
        else if (down & WPAD_BUTTON_2)     osk_send(' ');
        else if (down & WPAD_BUTTON_PLUS)  osk_send(0x0D);
        break;
    }
}

/* ---------- main ---------- */

static void init_video(void)
{
    VIDEO_Init();
    WPAD_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 10, 10, rmode->fbWidth, rmode->xfbHeight - 10,
                 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    CON_GetMetrics(&con_cols, &con_rows);
}

int main(int argc, char **argv)
{
    init_video();
    srand(time(NULL));
    set_defaults();

    if (fatInitDefault()) load_config();
    if (nservers == 0) add_default_servers();

    if (KEYBOARD_Init(NULL) == 0) kbd_ok = 1;

    while (running) {
        WPAD_ScanPads();
        on_pad(WPAD_ButtonsDown(0), WPAD_ButtonsHeld(0));
        pump_keyboard();
        pump_network();                  /* keeps PING/PONG alive even while a menu is open */
        if (sock < 0 && reconnect_at && time(NULL) >= reconnect_at &&
            state == ST_CHAT && net_ready) {
            reconnect_at = 0;
            addline("Attempting to reconnect...");
            connect_server();
        }
        if (want_menu) leave_chat("wiirc");
        if (dirty || need_clear) redraw();
        VIDEO_WaitVSync();
    }

    if (sock >= 0) {
        send_irc("QUIT :wiirc");
        usleep(150 * 1000);
        net_close(sock);
    }
    return 0;
}
