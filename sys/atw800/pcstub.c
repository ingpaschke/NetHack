/* pcstub.c - pcsys.c replacements for the ATW800 port.
 *
 * The PC/TOS config base expects these from pcsys.c.  The transputer has
 * no console, disk or shell, so they are stubs here. */
#include "hack.h"

extern long __sys_time(void); /* libt800: seconds since epoch, host clock */

/* animation pacing is host-side (NW_DELAY) */
void msleep(unsigned ms) { (void) ms; }

/* the link file protocol is always binary */
int setmode(int fd, int mode) { (void) fd; (void) mode; return 0; }

/* MICRO wants a real nethack_exit (elsewhere it is #defined to exit) */
void nethack_exit(int code) { exit(code); }

/* no shell to spawn */
int dosh(void) { return 0; }

/* seed from the host clock */
unsigned long sys_random_seed(void)
{
    return (unsigned long) __sys_time() ^ 0x9e3779b9UL;
}

/* wizard-mode tile viewer; not applicable */
void tileview(boolean on) { (void) on; }

/* per-game UUID unused on this port */
void get_nhuuid(void) { }
void free_nhuuid(void) { }

/* append the path separator if the name lacks one */
void append_slash(char *name)
{
    char *p;
    if (!*name)
        return;
    p = name + (strlen(name) - 1);
    if (*p != '/' && *p != '\\' && *p != ':') {
        *++p = '/';
        *++p = '\0';
    }
}

/* Keep existing short saves and their level names.  For longer player
 * names, use a case-insensitive 8.3 key and check the owner on open. */
static char save_stem[PL_NSIZ];

const char *
atw_file_stem(void)
{
    return *save_stem ? save_stem : svp.plname;
}

static void
stop_startup(const char *reason)
{
    if (reason)
        raw_print(reason);
    exit_nhwindows(NULL);
    nh_terminate(reason ? EXIT_FAILURE : EXIT_SUCCESS);
}

static long
checkpoint_size(void)
{
    FILE *f;
    long size;
    set_levelfile_name(gl.lock, 0);
    f = fopen(fqname(gl.lock, LEVELPREFIX, 0), "rb");
    if (!f)
        return -1;
    size = fseek(f, 0L, SEEK_END) == 0 ? ftell(f) : -1;
    fclose(f);
    if (size < 0)
        stop_startup("Cannot read checkpoint. Files left in place.");
    return size;
}

static boolean
has_save(void)
{
    char owner[PL_NSIZ_PLUS];
    NHFILE *f;

    set_savefile_name(TRUE);
    f = open_savefile();
    if (!f)
        return FALSE;
    if (lseek(f->fd, 0L, SEEK_END)
            <= (off_t) (2 + get_critical_size_count()
                        + sizeof(struct version_info) + sizeof(int)
                        + sizeof owner)
        || lseek(f->fd, 0L, SEEK_SET) != 0
        || validate(f, gs.SAVEF, TRUE, UTD_QUIETLY) != SF_UPTODATE
        || get_plname_from_file(f, owner, sizeof owner, TRUE)
        || strcmpi(owner, svp.plname)) {
        close_nhfile(f);
        stop_startup("Invalid save or different player or version. Files left in place.");
    }
    close_nhfile(f);
    return TRUE;
}

void
atw_prepare_game(void)
{
    char previous[PL_NSIZ + 4], shortlock[9];
    const char *p;
    boolean saved;
    long size;

    Strcpy(save_stem, svp.plname);
    regularize(save_stem);
    Sprintf(previous, "%s_99", save_stem);
    if (strlen(save_stem) > 8) {
        unsigned long key = 0;
        for (p = svp.plname; *p; ++p)
            key = key * 131UL + (unsigned char) lowc(*p);
        Sprintf(save_stem, "N%07lX", key & 0x0fffffffUL);
    }
    Snprintf(shortlock, sizeof shortlock, "%.8s_99", save_stem);
    saved = has_save();
    if (!saved && strlen(svp.plname) > 8) {
        /* Long-name files created by the original MiNT release. */
        char key[9];
        Strcpy(key, save_stem);
        Strcpy(save_stem, svp.plname);
        regularize(save_stem);
        if (!(saved = has_save()))
            Strcpy(save_stem, key);
    }

    Strcpy(gl.lock, shortlock);
    size = checkpoint_size();
    if (size < 0 && strlen(previous) > 8) {
        Strcpy(gl.lock, previous);
        size = checkpoint_size();
    }
    /* A cancelled character selection leaves just the pid, no game. */
    if (size >= 0 && size < (long) sizeof(int))
        stop_startup("Incomplete checkpoint. Files left in place.");
    if (size > (long) sizeof(int)) {
        if (saved)
            stop_startup("Both a save and a checkpoint exist. Back up the game folder first.");
        if (y_n("An interrupted game was found. Recover it?") != 'y')
            stop_startup(NULL);
        if (!recover_savefile())
            stop_startup("Recovery failed. Checkpoint files left in place.");
        program_state.in_self_recover = FALSE;
    }
    Strcpy(gl.lock, shortlock);
}
