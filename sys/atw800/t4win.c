/* t4win.c - the windowport over t8call: the shim callback
 * cb(name, ret_ptr, fmt, ...) becomes calls on the host by name.
 *
 * The call table is nhcall.h; each row is looked up once
 * and its signature checked against the host's.  Local here: the
 * glyph-row batcher, the menu identifier table, the extended-command
 * table shipment and the player selection menus.
 */
#include "hack.h"
#include "dlb.h"
#include "func_tab.h"
#include "nhcall.h"
#include "t8call.h"
#include "t800host.h"

/* ---- the rows, looked up on first use ------------------------------ */

static const char *nhc_name[NHC_N] = {
#define NHC_NAME(name, sig) "nh_" #name,
    NHCALL_TABLE(NHC_NAME)
#undef NHC_NAME
};
static const char *nhc_sig[NHC_N] = {
#define NHC_SIG(name, sig) sig,
    NHCALL_TABLE(NHC_SIG)
#undef NHC_SIG
};
static int nhc_id[NHC_N];
static int host_ver = 1;

/* row id, looked up on first use; a missing or mismatched row is fatal */
static int nh(enum nhc_id which)
{
    if (nhc_id[which] <= 0) {
        int id = t8call_lookup(nhc_name[which], nhc_sig[which]);
        if (id < 0) {
            printf("t800 nethack: host lacks %s %s (errno %d, host says '%s')\n",
                   nhc_name[which], nhc_sig[which], t8call_errno, t8call_hostsig);
            exit(3);
        }
        nhc_id[which] = id;
    }
    return nhc_id[which];
}

static void
sync_menu_keys(void)
{
    static int host_id, sent;
    static char previous[NUM_MENUCMDS];
    char keys[NUM_MENUCMDS] = { 0 };
    int cmd;

    if (!host_id)
        host_id = t8call_lookup(NHC_MENU_KEYS, NHC_MENU_KEYS_SIG);
    if (host_id <= 0)
        return;

    for (cmd = MENUCMD_NONE + 1; cmd < NUM_MENUCMDS; cmd++)
        keys[cmd] = get_menu_cmd_key(cmd);
    if (!sent || memcmp(keys, previous, sizeof keys)) {
        t8call(host_id, keys, (int) sizeof keys);
        if (!t8call_errno) {
            memcpy(previous, keys, sizeof keys);
            sent = 1;
        }
    }
}

/* ---- row-batched glyphs (nh_glyphrow) ----------------------------
   consecutive print_glyph cells of one row go out as one nh_glyphrow
   post of NHC_CELL bytes per cell; any other RPC flushes the pending
   row first, so ordering is preserved */
static unsigned char grow[COLNO * NHC_CELL];
static long grow_win = -1, grow_y, grow_x0;
static int grow_n;

static void grow_flush(void)
{
    if (grow_n <= 0)
        return;
    t8call_post(nh(NHC_glyphrow), (int) grow_win, (int) grow_y, (int) grow_x0,
                grow, grow_n * NHC_CELL);
    grow_n = 0;
}

static void grow_add(long win, long x, long y, const glyph_info *gi,
                     const glyph_info *bk)
{
    int maxn = (__t800_host_chunk() - 40) / NHC_CELL;
    long tile = (gi && gi->glyph != NO_GLYPH) ? gi->gm.tileidx : -1;
    long bktile = (bk && bk->glyph != NO_GLYPH) ? bk->gm.tileidx : -1;
    unsigned char *c;

    if (maxn > COLNO)
        maxn = COLNO;
    if (grow_n > 0
        && (win != grow_win || y != grow_y || x != grow_x0 + grow_n
            || grow_n >= maxn))
        grow_flush();
    if (grow_n == 0) {
        grow_win = win;
        grow_y = y;
        grow_x0 = x;
    }
    c = grow + grow_n * NHC_CELL;
    c[0] = (unsigned char) (gi ? gi->ttychar : ' ');
    c[1] = (unsigned char) (gi ? gi->gm.sym.color : 0);
    t8_st16(c + 2, (unsigned) (gi ? gi->gm.glyphflags : 0));
    c[4] = (unsigned char) (bk ? bk->ttychar : 0);
    t8_st16(c + 5, (unsigned) (tile & 0xffffL));
    t8_st16(c + 7, (unsigned) (bktile & 0xffffL));
    grow_n++;
}

/* ---- menu identifier table -------------------------------------- */

/* Keep identifiers local. Never send a pointer over the link. */
struct local_menu {
    winid win;
    int count, capacity, rows;
    menu_item *items;
    struct local_menu *next;
};
static struct local_menu *menus;

static struct local_menu *
find_menu(winid win, boolean create)
{
    struct local_menu *m;
    for (m = menus; m; m = m->next)
        if (m->win == win)
            return m;
    if (!create)
        return NULL;
    m = (struct local_menu *) alloc(sizeof *m);
    memset(m, 0, sizeof *m);
    m->win = win;
    m->next = menus;
    return menus = m;
}

static void
drop_menu(winid win)
{
    struct local_menu **pp, *m;
    for (pp = &menus; (m = *pp) != NULL; pp = &m->next)
        if (m->win == win) {
            *pp = m->next;
            if (m->items)
                free(m->items);
            free(m);
            return;
        }
}

static int
read_choices(winid win, int how, menu_item **out)
{
    struct local_menu *m = find_menu(win, FALSE);
    long pairs[2 * 256]; /* terminal renderer has a 256-row table */
    int total = 0, off = 0;
    menu_item *answer = NULL;

    if (!out)
        return -1;
    *out = NULL;
    if (!m)
        return -1;
    if (host_ver < 6 && m->rows > 256) {
        raw_print("Menu exceeds this terminal's 256 row limit.");
        return -1;
    }
    do {
        int i, cap = host_ver >= 6 ? 2 * NHC_PAGE : 2 * 256;
        int n = cap;
        long count = host_ver >= 6
            ? t8call(nh(NHC_choices), win, how, off, pairs, &n)
            : t8call(nh(NHC_menu_sel), win, how, pairs, &n);

        if (t8call_errno || count < 0 || count > m->count
            || n < 0 || n > cap || (n & 1)
            || (off && count != total) || off + n / 2 > count
            || (count && !n) || (host_ver < 6 && count != n / 2))
            goto cancel;
        if (!count)
            return 0;
        if (!off) {
            total = (int) count;
            answer = (menu_item *) alloc(total * sizeof *answer);
        }
        for (i = 0; i < n; i += 2) {
            long idx = pairs[i];
            if (idx < 0 || idx >= m->count)
                goto cancel;
            answer[off] = m->items[idx];
            answer[off++].count = pairs[i + 1];
        }
    } while (off < total);
    *out = answer;
    return total;
 cancel:
    if (answer)
        free(answer);
    return -1;
}

static int
history_limit(void)
{
    return min(max(iflags.msg_history, 20U), NHC_HISTORY_MAX);
}

static char *history[NHC_HISTORY_MAX];
static int hist_len, hist_iter;

static void
remember(const char *msg)
{
    if (!msg || !*msg)
        return;
    while (hist_len >= history_limit()) {
        free(history[0]);
        --hist_len;
        memmove(history, history + 1, hist_len * sizeof *history);
    }
    history[hist_len++] = dupstr(msg);
}

/* Version 5 is the SDK terminal. Negotiate the GEM additions before
 * initialization so even the first map window has the right metrics. */
static void
sync_settings(void)
{
    extern boolean status_activefields[];
    static int last[4] = { -1, 0, 0, 0 };
    int i, values[4];

    if (host_ver < 6)
        return;
    values[0] = (iflags.wc_ascii_map ? NHC_ASCII : 0)
                | (iflags.wc2_hitpointbar ? NHC_HPBAR : 0)
                | (iflags.hilite_pet ? NHC_PETS : 0);
    values[1] = 0;
    for (i = 0; i < MAXBLSTATS; ++i)
        if (status_activefields[i])
            values[1] |= 1U << i;
    values[2] = iflags.menuinvertmode;
    values[3] = history_limit();
    if (memcmp(values, last, sizeof last)) {
        t8call(nh(NHC_settings), values[0], values[1], values[2], values[3]);
        if (!t8call_errno)
            memcpy(last, values, sizeof last);
    }
}

int
kbhit(void)
{
    return host_ver >= 6 && t8call(nh(NHC_kbhit)) > 0;
}

static int
input_key(long key)
{
    if (key == NHC_QUIT) {
        (void) done2(); /* GEM has returned to the server loop */
        return '\033';
    }
    if (key == NHC_TOGGLE) {
        iflags.wc_ascii_map = !iflags.wc_ascii_map;
        iflags.wc_tiled_map = !iflags.wc_ascii_map;
        sync_settings();
        return C('r');
    }
    return (int) key;
}

static void
send_conditions(const unsigned long *mask, unsigned long *colors,
                int chg, int pct, int color)
{
    unsigned char data[4 + 2 * NHC_CONDITIONS] = { 0 };
    int b, i;
    t8_st32(data, mask ? *mask : 0);
    if (host_ver >= 6) {
        for (b = 0; b < NHC_CONDITIONS; ++b) {
            unsigned long bit = 1UL << b;
            int clr = NO_COLOR, attr = 0;
            if (colors) {
                for (i = 0; i < CLR_MAX; ++i)
                    if (colors[i] & bit) {
                        clr = i;
                        break;
                    }
                for (i = HL_ATTCLR_BOLD; i < BL_ATTCLR_MAX; ++i)
                    if (colors[i] & bit)
                        attr |= 1 << (i - HL_ATTCLR_NONE);
            }
            data[4 + 2*b] = (unsigned char) clr;
            data[5 + 2*b] = (unsigned char) attr;
        }
    }
    t8call_post(nh(NHC_status), BL_CONDITION, chg, pct, color, data,
                host_ver >= 6 ? (int) sizeof data : 8);
}

/* ---- the callback ----------------------------------------------- */

union nwarg { long i; void *p; };

/* Player selection after the GEM windowport's Gem_player_selection:
   role/race/gender/alignment menus with the monster glyph per choice,
   driven through the standard windowport calls. */
static void
t800_player_selection(void)
{
    short i, k, n;
    char pick4u = 'n', pbuf[QBUFSZ], lastch = 0, currch;
    winid win;
    anything any;
    menu_item *selected = NULL;

    rigid_role_checks();

    if (!flags.randomall
        && (flags.initrole == ROLE_NONE || flags.initrace == ROLE_NONE
            || flags.initgend == ROLE_NONE || flags.initalign == ROLE_NONE)) {
        pick4u = yn_function(build_plselection_prompt(
                                 pbuf, QBUFSZ, flags.initrole, flags.initrace,
                                 flags.initgend, flags.initalign),
                             ynqchars, 'n', TRUE);
        if (pick4u == 'q') {
        give_up:
            if (selected)
                free((genericptr_t) selected);
            nh_terminate(EXIT_SUCCESS);
            /*NOTREACHED*/
            return;
        }
    }

    /* role */
    if (flags.initrole < 0) {
        if (pick4u == 'y' || flags.initrole == ROLE_RANDOM
            || flags.randomall) {
            flags.initrole = pick_role(flags.initrace, flags.initgend,
                                       flags.initalign, PICK_RANDOM);
            if (flags.initrole < 0) {
                pline("Incompatible role!");
                flags.initrole = randrole(FALSE);
            }
        } else {
            win = create_nhwindow(NHW_MENU);
            start_menu(win, MENU_BEHAVE_STANDARD);
            any.a_void = 0;
            for (i = 0; roles[i].name.m; i++) {
                if (ok_role(i, flags.initrace, flags.initgend,
                            flags.initalign)) {
                    glyph_info gi;
                    int glyph = monnum_to_glyph(roles[i].mnum, MALE);
                    map_glyphinfo(0, 0, glyph, 0, &gi);
                    any.a_int = i + 1;
                    currch = lowc(roles[i].name.m[0]);
                    if (currch == lastch)
                        currch = highc(currch);
                    add_menu(win, &gi, &any, currch, 0, ATR_NONE,
                             NO_COLOR, an(roles[i].name.m), MENU_ITEMFLAGS_NONE);
                    lastch = currch;
                }
            }
            any.a_int = pick_role(flags.initrace, flags.initgend,
                                  flags.initalign, PICK_RANDOM) + 1;
            if (any.a_int == 0)
                any.a_int = randrole(FALSE) + 1;
            add_menu(win, &nul_glyphinfo, &any, '*', 0, ATR_NONE, NO_COLOR,
                     "Random", MENU_ITEMFLAGS_NONE);
            any.a_int = i + 1;
            add_menu(win, &nul_glyphinfo, &any, 'q', 0, ATR_NONE, NO_COLOR,
                     "Quit", MENU_ITEMFLAGS_NONE);
            end_menu(win, "Pick a role");
            n = select_menu(win, PICK_ONE, &selected);
            destroy_nhwindow(win);
            if (n != 1 || selected[0].item.a_int == any.a_int)
                goto give_up;
            flags.initrole = selected[0].item.a_int - 1;
            free((genericptr_t) selected), selected = 0;
        }
    }

    /* race */
    if (flags.initrace < 0 || !validrace(flags.initrole, flags.initrace)) {
        if (pick4u == 'y' || flags.initrace == ROLE_RANDOM
            || flags.randomall) {
            flags.initrace = pick_race(flags.initrole, flags.initgend,
                                       flags.initalign, PICK_RANDOM);
            if (flags.initrace < 0) {
                pline("Incompatible race!");
                flags.initrace = randrace(flags.initrole);
            }
        } else {
            n = 0; k = 0;
            for (i = 0; races[i].noun; i++)
                if (ok_race(flags.initrole, i, flags.initgend,
                            flags.initalign)) { n++; k = i; }
            if (n == 0)
                for (i = 0; races[i].noun; i++)
                    if (validrace(flags.initrole, i)) { n++; k = i; }
            if (n > 1) {
                win = create_nhwindow(NHW_MENU);
                start_menu(win, MENU_BEHAVE_STANDARD);
                any.a_void = 0;
                for (i = 0; races[i].noun; i++)
                    if (ok_race(flags.initrole, i, flags.initgend,
                                flags.initalign)) {
                        glyph_info gi;
                        int glyph = monnum_to_glyph(races[i].mnum, MALE);
                        map_glyphinfo(0, 0, glyph, 0, &gi);
                        any.a_int = i + 1;
                        add_menu(win, &gi, &any, races[i].noun[0], 0,
                                 ATR_NONE, NO_COLOR, races[i].noun, MENU_ITEMFLAGS_NONE);
                    }
                any.a_int = pick_race(flags.initrole, flags.initgend,
                                      flags.initalign, PICK_RANDOM) + 1;
                if (any.a_int == 0)
                    any.a_int = randrace(flags.initrole) + 1;
                add_menu(win, &nul_glyphinfo, &any, '*', 0, ATR_NONE, NO_COLOR,
                         "Random", MENU_ITEMFLAGS_NONE);
                any.a_int = i + 1;
                add_menu(win, &nul_glyphinfo, &any, 'q', 0, ATR_NONE, NO_COLOR,
                         "Quit", MENU_ITEMFLAGS_NONE);
                Sprintf(pbuf, "Pick the race of your %s",
                        roles[flags.initrole].name.m);
                end_menu(win, pbuf);
                n = select_menu(win, PICK_ONE, &selected);
                destroy_nhwindow(win);
                if (n != 1 || selected[0].item.a_int == any.a_int)
                    goto give_up;
                k = selected[0].item.a_int - 1;
                free((genericptr_t) selected), selected = 0;
            }
            flags.initrace = k;
        }
    }

    /* gender */
    if (flags.initgend < 0
        || !validgend(flags.initrole, flags.initrace, flags.initgend)) {
        if (pick4u == 'y' || flags.initgend == ROLE_RANDOM
            || flags.randomall) {
            flags.initgend = pick_gend(flags.initrole, flags.initrace,
                                       flags.initalign, PICK_RANDOM);
            if (flags.initgend < 0) {
                pline("Incompatible gender!");
                flags.initgend = randgend(flags.initrole, flags.initrace);
            }
        } else {
            n = 0; k = 0;
            for (i = 0; i < ROLE_GENDERS; i++)
                if (ok_gend(flags.initrole, flags.initrace, i,
                            flags.initalign)) { n++; k = i; }
            if (n == 0)
                for (i = 0; i < ROLE_GENDERS; i++)
                    if (validgend(flags.initrole, flags.initrace, i)) { n++; k = i; }
            if (n > 1) {
                win = create_nhwindow(NHW_MENU);
                start_menu(win, MENU_BEHAVE_STANDARD);
                any.a_void = 0;
                for (i = 0; i < ROLE_GENDERS; i++)
                    if (ok_gend(flags.initrole, flags.initrace, i,
                                flags.initalign)) {
                        glyph_info gi;
                        int glyph = monnum_to_glyph(roles[flags.initrole].mnum,
                                                    i == 0 ? MALE : FEMALE);
                        map_glyphinfo(0, 0, glyph, 0, &gi);
                        any.a_int = i + 1;
                        add_menu(win, &gi, &any, genders[i].adj[0], 0,
                                 ATR_NONE, NO_COLOR, genders[i].adj, MENU_ITEMFLAGS_NONE);
                    }
                any.a_int = pick_gend(flags.initrole, flags.initrace,
                                      flags.initalign, PICK_RANDOM) + 1;
                if (any.a_int == 0)
                    any.a_int = randgend(flags.initrole, flags.initrace) + 1;
                add_menu(win, &nul_glyphinfo, &any, '*', 0, ATR_NONE, NO_COLOR,
                         "Random", MENU_ITEMFLAGS_NONE);
                any.a_int = i + 1;
                add_menu(win, &nul_glyphinfo, &any, 'q', 0, ATR_NONE, NO_COLOR,
                         "Quit", MENU_ITEMFLAGS_NONE);
                Sprintf(pbuf, "Pick the gender of your %s %s",
                        races[flags.initrace].adj,
                        roles[flags.initrole].name.m);
                end_menu(win, pbuf);
                n = select_menu(win, PICK_ONE, &selected);
                destroy_nhwindow(win);
                if (n != 1 || selected[0].item.a_int == any.a_int)
                    goto give_up;
                k = selected[0].item.a_int - 1;
                free((genericptr_t) selected), selected = 0;
            }
            flags.initgend = k;
        }
    }

    /* alignment */
    if (flags.initalign < 0
        || !validalign(flags.initrole, flags.initrace, flags.initalign)) {
        if (pick4u == 'y' || flags.initalign == ROLE_RANDOM
            || flags.randomall) {
            flags.initalign = pick_align(flags.initrole, flags.initrace,
                                         flags.initgend, PICK_RANDOM);
            if (flags.initalign < 0) {
                pline("Incompatible alignment!");
                flags.initalign = randalign(flags.initrole, flags.initrace);
            }
        } else {
            n = 0; k = 0;
            for (i = 0; i < ROLE_ALIGNS; i++)
                if (ok_align(flags.initrole, flags.initrace, flags.initgend,
                             i)) { n++; k = i; }
            if (n == 0)
                for (i = 0; i < ROLE_ALIGNS; i++)
                    if (validalign(flags.initrole, flags.initrace, i)) { n++; k = i; }
            if (n > 1) {
                win = create_nhwindow(NHW_MENU);
                start_menu(win, MENU_BEHAVE_STANDARD);
                any.a_void = 0;
                for (i = 0; i < ROLE_ALIGNS; i++)
                    if (ok_align(flags.initrole, flags.initrace,
                                 flags.initgend, i)) {
                        glyph_info gi;
                        int glyph = monnum_to_glyph(roles[flags.initrole].mnum,
                                                    flags.initgend > 0 ? FEMALE : MALE);
                        map_glyphinfo(0, 0, glyph, 0, &gi);
                        any.a_int = i + 1;
                        add_menu(win, &gi, &any, aligns[i].adj[0], 0,
                                 ATR_NONE, NO_COLOR, aligns[i].adj, MENU_ITEMFLAGS_NONE);
                    }
                any.a_int = pick_align(flags.initrole, flags.initrace,
                                       flags.initgend, PICK_RANDOM) + 1;
                if (any.a_int == 0)
                    any.a_int = randalign(flags.initrole, flags.initrace) + 1;
                add_menu(win, &nul_glyphinfo, &any, '*', 0, ATR_NONE, NO_COLOR,
                         "Random", MENU_ITEMFLAGS_NONE);
                any.a_int = i + 1;
                add_menu(win, &nul_glyphinfo, &any, 'q', 0, ATR_NONE, NO_COLOR,
                         "Quit", MENU_ITEMFLAGS_NONE);
                Sprintf(pbuf, "Pick the alignment of your %s %s %s",
                        genders[flags.initgend].adj,
                        races[flags.initrace].adj,
                        (flags.initgend && roles[flags.initrole].name.f)
                            ? roles[flags.initrole].name.f
                            : roles[flags.initrole].name.m);
                end_menu(win, pbuf);
                n = select_menu(win, PICK_ONE, &selected);
                destroy_nhwindow(win);
                if (n != 1 || selected[0].item.a_int == any.a_int)
                    goto give_up;
                k = selected[0].item.a_int - 1;
                free((genericptr_t) selected), selected = 0;
            }
            flags.initalign = k;
        }
    }
}

void t800_rpc_cb(const char *name, void *ret_ptr, const char *fmt, ...)
{
    va_list ap;
    union nwarg a[10];
    const char *f = fmt + 1;
    int n = 0;

    va_start(ap, fmt);
    for (; *f && *f != 'v' && n < 10; f++, n++) {
        /* The shared shim describes the opaque menu identifier as an
           integer for JS. In the native callback it is a pointer. */
        if (*f == 's' || *f == 'p'
            || (n == 2 && !strcmp(name, "shim_add_menu")))
            a[n].p = va_arg(ap, void *);
        else
            a[n].i = va_arg(ap, int);   /* i b c 0 1 2: promoted */
    }
    va_end(ap);

    /* default returns */
    if (ret_ptr) {
        switch (fmt[0]) {
        case 'i': *(int *)ret_ptr = 0; break;
        case 'c': *(char *)ret_ptr = 0; break;
        case 'b': *(boolean *)ret_ptr = FALSE; break;
        case '2': *(short *)ret_ptr = 0; break;
        case 's': case 'p': *(void **)ret_ptr = 0; break;
        default: break;
        }
    }
    name += 5;                          /* skip "shim_" */

    if (grow_n > 0 && strcmp(name, "print_glyph") != 0)
        grow_flush();                   /* keep RPC order */

    if (!strcmp(name, "print_glyph")) {
        grow_add(a[0].i, a[1].i, a[2].i,
                 (const glyph_info *)a[3].p, (const glyph_info *)a[4].p);
    } else if (!strcmp(name, "putstr")) {
        if (a[0].i == WIN_MESSAGE && WIN_MESSAGE != WIN_ERR)
            remember((const char *) a[2].p);
        t8call_post(nh(NHC_putstr), (int)a[0].i, (int)a[1].i, (const char *)a[2].p);
    } else if (!strcmp(name, "curs")) {
        t8call_post(nh(NHC_curs), (int)a[0].i, (int)a[1].i, (int)a[2].i);
    } else if (!strcmp(name, "create_nhwindow")) {
        long r = t8call(nh(NHC_create), (int)a[0].i);
        if (ret_ptr) *(int *)ret_ptr = (int)r;
    } else if (!strcmp(name, "clear_nhwindow")) {
        t8call_post(nh(NHC_clear), (int)a[0].i);
    } else if (!strcmp(name, "display_nhwindow")) {
        /* blocking (--More--) needs the host's ack/key; a plain flush
           is void and pipelines */
        if (a[1].i) {
            sync_menu_keys();
            t8call(nh(NHC_display), (int)a[0].i, 1);
        } else
            t8call_post(nh(NHC_display), (int)a[0].i, 0);
    } else if (!strcmp(name, "destroy_nhwindow")) {
        drop_menu((winid) a[0].i);
        t8call(nh(NHC_destroy), (int)a[0].i);
    } else if (!strcmp(name, "nhgetch")) {
        int r = input_key(t8call(nh(NHC_getch), (int)iflags.num_pad));
        if (ret_ptr) *(int *)ret_ptr = (int)r;
    } else if (!strcmp(name, "nh_poskey")) {
        short x = 0, y = 0;
        int mod = 0;
        long key = t8call(nh(NHC_poskey), (int)iflags.num_pad, &x, &y, &mod);
        if (ret_ptr) *(int *)ret_ptr = input_key(key);
        if (a[0].p) *(coordxy *)a[0].p = (coordxy)x;
        if (a[1].p) *(coordxy *)a[1].p = (coordxy)y;
        if (a[2].p) *(int *)a[2].p = mod;
    } else if (!strcmp(name, "yn_function")) {
        int count = 0;
        long r = t8call(nh(host_ver >= 6 ? NHC_ynnum : NHC_ynfn), (int)a[2].i,
                        (const char *)a[0].p, (const char *)a[1].p, &count);
        yn_number = (!t8call_errno && r == '#' && count > 0) ? count : 0;
        if (ret_ptr) *(char *)ret_ptr = t8call_errno ? '\033' : (char)r;
    } else if (!strcmp(name, "getlin")) {
        if (a[1].p) {
            ((char *)a[1].p)[0] = 0;
            t8call(nh(NHC_getlin), (const char *)a[0].p, (char *)a[1].p);
        }
    } else if (!strcmp(name, "start_menu")) {
        struct local_menu *m = find_menu((winid) a[0].i, TRUE);
        m->count = m->rows = 0;
        sync_settings();
        t8call(nh(NHC_menu_start), (int)a[0].i, (int)a[1].i);
    } else if (!strcmp(name, "add_menu")) {
        /* args: win glyphinfo identifier ch gch attr clr str flags */
        const glyph_info *gi = (const glyph_info *)a[1].p;
        const anything *id = (const anything *)a[2].p;
        int idx = -1, fl = 0;
        struct local_menu *m = find_menu((winid) a[0].i, TRUE);
        ++m->rows;
        if (id && id->a_void) {
            if (m->count == m->capacity) {
                m->capacity = m->capacity ? 2 * m->capacity : 16;
                m->items = (menu_item *) re_alloc((long *) m->items,
                                      m->capacity * sizeof *m->items);
            }
            idx = m->count++;
            m->items[idx].item = *id;
            m->items[idx].itemflags = (unsigned) a[8].i;
            m->items[idx].count = -1;
            fl = 2;
            if (a[8].i & MENU_ITEMFLAGS_SELECTED) fl |= 1;
            if (a[8].i & MENU_ITEMFLAGS_SKIPINVERT) fl |= NHC_SKIPINVERT;
        }
        t8call(nh(NHC_menu_add), (int)a[0].i, idx, (int)a[3].i, (int)a[4].i,
               (int)a[5].i, (int)a[6].i, gi ? (int)gi->ttychar : 0, fl,
               (gi && gi->glyph != NO_GLYPH) ? (int)gi->gm.tileidx : -1,
               (const char *)a[7].p);
    } else if (!strcmp(name, "end_menu")) {
        t8call(nh(NHC_menu_end), (int)a[0].i, (const char *)a[1].p);
    } else if (!strcmp(name, "select_menu")) {
        int result;
        sync_menu_keys();
        result = read_choices((winid) a[0].i, (int) a[1].i, (menu_item **) a[2].p);
        if (ret_ptr) *(int *)ret_ptr = result;
    } else if (!strcmp(name, "raw_print") || !strcmp(name, "raw_print_bold")) {
        t8call(nh(NHC_rawprint), name[9] != 0, (const char *)a[0].p);
    } else if (!strcmp(name, "exit_nhwindows")) {
        t8call(nh(NHC_exit), (const char *)a[0].p);
    } else if (!strcmp(name, "status_update")) {
        /* args: fld ptr chg pct color colormasks */
        long fld = a[0].i;
        const void *payload = a[1].p;
        int n;
        sync_settings();
        if (fld == BL_CONDITION) {
            send_conditions(payload, a[5].p, a[2].i, a[3].i, a[4].i);
            return;
        } else {
            payload = payload ? payload : "";
            n = (int)strlen((const char *)payload);
        }
        t8call_post(nh(NHC_status), (int)fld, (int)a[2].i, (int)a[3].i, (int)a[4].i,
                    payload, n);
    } else if (!strcmp(name, "cliparound")) {
        t8call_post(nh(NHC_cliparound), (int)a[0].i, (int)a[1].i);
    } else if (!strcmp(name, "get_ext_cmd")) {
        /* ship the extended-command table once (chunked), then let the
           host run its completing input and return the extcmdlist index */
        static int extlist_sent;
        if (!extlist_sent) {
            static unsigned char tab[440];
            int k = 0, first = 1;
            while (extcmdlist[k].ef_txt) {
                int at = 0, cnt = 0;
                while (extcmdlist[k].ef_txt) {
                    const struct ext_func_tab *e = &extcmdlist[k];
                    int l = (int)strlen(e->ef_txt);
                    if (at + 10 + l > (int)sizeof tab)
                        break;
                    if (!(e->flags & INTERNALCMD)
                        && (!(e->flags & WIZMODECMD) || wizard)) {
                        t8_st32(tab + at, (t8_u32)k);
                        t8_st32(tab + at + 4, (e->flags & AUTOCOMPLETE) ? 1 : 0);
                        t8_st16(tab + at + 8, (unsigned)l);
                        memcpy(tab + at + 10, e->ef_txt, (size_t)l);
                        at += 10 + l;
                        cnt++;
                    }
                    k++;
                }
                t8call_post(nh(NHC_extlist), first, cnt, tab, at);
                first = 0;
            }
            extlist_sent = 1;
        }
        {
            long r;

            sync_menu_keys();
            r = t8call(nh(NHC_extcmd));
            if (ret_ptr) *(int *)ret_ptr = t8call_errno ? -1 : (int)r;
        }
    } else if (!strcmp(name, "mark_synch") || !strcmp(name, "wait_synch")) {
        t8call(nh(NHC_sync));
    } else if (!strcmp(name, "nhbell")) {
        t8call(nh(NHC_bell));
    } else if (!strcmp(name, "delay_output")) {
        /* post, not call: the host paces the frame delay itself, and
           posts are FIFO so it lands between consecutive frames */
        t8call_post(nh(NHC_delay));
    } else if (!strcmp(name, "askname")) {
        /* the host prompts for the name in its own style */
        char nm[PL_NSIZ];
        nm[0] = 0;
        t8call(nh(NHC_askname), nm);
        if (nm[0])
            strcpy(svp.plname, nm);
    } else if (!strcmp(name, "preference_update")) {
        sync_settings();
    } else if (!strcmp(name, "getmsghistory")) {
        if (a[0].i)
            hist_iter = 0;
        if (ret_ptr && hist_iter < hist_len)
            *(char **) ret_ptr = history[hist_iter++];
    } else if (!strcmp(name, "putmsghistory")) {
        const char *msg = (const char *) a[0].p;
        if (a[1].i && msg && iflags.window_inited && WIN_MESSAGE != WIN_ERR) {
            remember(msg);
            if (host_ver >= 6)
                t8call_post(nh(NHC_history), msg);
            else
                t8call_post(nh(NHC_putstr), (int) WIN_MESSAGE, 0, msg);
        }
    } else if (!strcmp(name, "display_file")) {
        /* Look in nhdat first, then on the host disk. */
        const char *fname = (const char *) a[0].p;
        dlb *df = dlb_fopen(fname, RDTMODE);
        char line[BUFSZ];

        if (!df) {
            if (a[1].i) {
                Snprintf(line, sizeof line, "Cannot open \"%s\".", fname);
                t8call(nh(NHC_rawprint), 0, line);
            }
        } else {
            long wid = t8call(nh(NHC_create), (int) NHW_TEXT);

            if (wid >= 0 && !t8call_errno) {
                while (dlb_fgets(line, sizeof line, df)) {
                    strip_newline(line);
                    if (strchr(line, '\t'))
                        (void) tabexpand(line);
                    t8call(nh(NHC_putstr), (int) wid, 0, line);
                }
                sync_menu_keys();
                t8call(nh(NHC_display), (int) wid, 1);
                t8call(nh(NHC_destroy), (int) wid);
            }
            (void) dlb_fclose(df);
        }
    } else if (!strcmp(name, "init_nhwindows")) {
        int settings = t8call_lookup(nhc_name[NHC_settings],
                                     nhc_sig[NHC_settings]);
        if (settings > 0) {
            nhc_id[NHC_settings] = settings;
            host_ver = NHC_VERSION;
            sync_settings();
        }
        host_ver = (int)t8call(nh(NHC_init), NHC_VERSION);
        iflags.window_inited = TRUE;
        printf("t800 nethack: host windowproc v%d\n", host_ver);
    } else if (!strcmp(name, "player_selection_or_tty")) {
        if (ret_ptr) *(boolean *)ret_ptr = TRUE;
    } else if (!strcmp(name, "player_selection")) {
        /* the shim reduces win_player_selection() to this callback */
        t800_player_selection();
    } else if (!strcmp(name, "message_menu")) {
        char answer = genl_message_menu((char) a[0].i, (int) a[1].i,
                                        (const char *) a[2].p);
        if (ret_ptr) *(char *)ret_ptr = answer;
    } else if (!strcmp(name, "doprev_message")) {
        t8call_post(nh(NHC_doprev));    /* Ctrl-P: recall previous message */
    }
    /* everything else: local no-op with the default return */
}
