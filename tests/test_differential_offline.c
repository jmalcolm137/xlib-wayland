/* test_differential_offline.c — display-free behavioural comparison target.
 *
 * Compiled and run against both the system Xorg libX11 and this tree's
 * libX11; the two outputs must be byte-identical.  Keep this file free of
 * mw_safe.h and of any Wayland/Wayland-shim-specific headers so the exact
 * same source and system X11 headers build both binaries. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

extern unsigned int KeySymToUcs4(KeySym keysym);

static int checks, failures;

static void out_str(const char *name, const char *s)
{
    printf("%s=", name);
    if (!s) { printf("(null)\n"); return; }
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c >= 32 && c < 127 && c != '\\') putchar(c);
        else printf("\\x%02x", c);
    }
    putchar('\n');
}

static void out_long(const char *name, long v) { printf("%s=%ld\n", name, v); }

static void check(const char *name, int ok)
{
    checks++;
    if (!ok) { failures++; printf("FAIL %s\n", name); }
}

static void run_regions(void)
{
    Region r1 = XCreateRegion(), r2 = XCreateRegion(), out = XCreateRegion();
    XRectangle clip;
    check("regions-created", r1 && r2 && out);
    out_long("region-empty", XEmptyRegion(r1));
    XRectangle a = { 10, 10, 20, 20 }, b = { 20, 10, 20, 20 };
    XUnionRectWithRegion(&a, r1, r1);
    XUnionRectWithRegion(&b, r2, r2);
    out_long("region-r1-empty", XEmptyRegion(r1));
    out_long("region-equal", XEqualRegion(r1, r2));
    out_long("region-pt-10-10", XPointInRegion(r1, 10, 10));
    out_long("region-pt-29-29", XPointInRegion(r1, 29, 29));
    out_long("region-pt-30-10", XPointInRegion(r1, 30, 10));
    out_long("region-rect-in", XRectInRegion(r1, 12, 12, 5, 5));
    out_long("region-rect-out", XRectInRegion(r1, 50, 50, 5, 5));
    out_long("region-rect-part", XRectInRegion(r1, 25, 15, 10, 10));

    XUnionRegion(r1, r2, out);
    XClipBox(out, &clip);
    printf("region-union=%d,%d,%u,%u\n", clip.x, clip.y, clip.width, clip.height);
    XIntersectRegion(r1, r2, out);
    XClipBox(out, &clip);
    printf("region-intersect=%d,%d,%u,%u\n", clip.x, clip.y, clip.width, clip.height);
    XSubtractRegion(r1, r2, out);
    XClipBox(out, &clip);
    printf("region-subtract=%d,%d,%u,%u\n", clip.x, clip.y, clip.width, clip.height);
    XXorRegion(r1, r2, out);
    printf("region-xor=%d%d%d\n", XPointInRegion(out, 15, 15),
           XPointInRegion(out, 25, 15), XPointInRegion(out, 35, 15));

    XOffsetRegion(r1, 5, -3);
    XClipBox(r1, &clip);
    printf("region-offset=%d,%d,%u,%u\n", clip.x, clip.y, clip.width, clip.height);
    XShrinkRegion(r1, 2, 3);
    XClipBox(r1, &clip);
    printf("region-shrink=%d,%d,%u,%u\n", clip.x, clip.y, clip.width, clip.height);
    XShrinkRegion(r1, 20, 20);
    out_long("region-shrunk-empty", XEmptyRegion(r1));

    XPoint lshape[] = {
        { 0, 0 }, { 20, 0 }, { 20, 10 }, { 10, 10 }, { 10, 20 }, { 0, 20 }
    };
    Region poly_eo = XPolygonRegion(lshape, 6, EvenOddRule);
    Region poly_wr = XPolygonRegion(lshape, 6, WindingRule);
    check("poly-created", poly_eo && poly_wr);
    printf("poly-l=%d%d%d%d\n", XPointInRegion(poly_eo, 5, 5),
           XPointInRegion(poly_eo, 15, 5), XPointInRegion(poly_eo, 5, 15),
           XPointInRegion(poly_eo, 15, 15));
    out_long("poly-eq", XEqualRegion(poly_eo, poly_wr));

    XPoint bowtie[] = { { 0, 0 }, { 20, 20 }, { 20, 0 }, { 0, 20 } };
    Region poly_bt = XPolygonRegion(bowtie, 4, EvenOddRule);
    printf("poly-bowtie=%d%d%d%d%d\n", poly_bt != NULL, XEmptyRegion(poly_bt),
           XPointInRegion(poly_bt, 2, 10), XPointInRegion(poly_bt, 18, 10),
           XPointInRegion(poly_bt, 10, 2));

    XPoint nested[] = {
        { 0, 0 }, { 40, 0 }, { 40, 40 }, { 0, 40 }, { 0, 0 },
        { 10, 10 }, { 30, 10 }, { 30, 30 }, { 10, 30 }, { 10, 10 }
    };
    Region n_eo = XPolygonRegion(nested, 10, EvenOddRule);
    Region n_wr = XPolygonRegion(nested, 10, WindingRule);
    printf("poly-nested=%d%d\n", XPointInRegion(n_eo, 20, 20),
           XPointInRegion(n_wr, 20, 20));

    XDestroyRegion(poly_eo); XDestroyRegion(poly_wr);
    XDestroyRegion(poly_bt); XDestroyRegion(n_eo); XDestroyRegion(n_wr);
    XDestroyRegion(r1); XDestroyRegion(r2); XDestroyRegion(out);
}

static void xrm_dump(const char *label, XrmDatabase db, const char *name,
                     const char *cls)
{
    char *type = NULL;
    XrmValue val;
    val.addr = NULL; val.size = 0;
    Bool ok = db ? XrmGetResource(db, name, cls, &type, &val) : False;
    printf("%s.get=%d ", label, ok);
    printf("type=");
    if (type) printf("%s", type); else printf("(null)");
    printf(" value=");
    if (val.addr && val.size) {
        size_t n = val.size;
        const char *p = val.addr;
        size_t len = 0;
        while (len < n && p[len]) len++;
        for (size_t i = 0; i < len; i++) {
            unsigned char c = (unsigned char)p[i];
            if (c >= 32 && c < 127 && c != '\\') putchar(c);
            else printf("\\x%02x", c);
        }
    } else printf("(none)");
    putchar('\n');
}

static void check_xrm(void)
{
    XrmInitialize();
    const char *spec =
        "# comment\n"
        "prog.title: Hello\n"
        "prog.geometry: 80x24+10-20\n"
        "prog*background: navy\n"
        "prog.background: black\n"
        "prog.foreground: white\n"
        "prog.multi:\t one \\\n two\n"
        "prog.empty:\n";
    XrmDatabase db = XrmGetStringDatabase(spec);
    check("xrm-db", db != NULL);
    xrm_dump("xrm-title", db, "prog.title", "Prog.Title");
    xrm_dump("xrm-geometry", db, "prog.geometry", "Prog.Geometry");
    xrm_dump("xrm-bg-exact", db, "prog.background", "Prog.Background");
    xrm_dump("xrm-bg-wild", db, "prog.foo.background", "Prog.Foo.Background");
    xrm_dump("xrm-fg", db, "prog.foreground", "Prog.Foreground");
    xrm_dump("xrm-multi", db, "prog.multi", "Prog.Multi");
    xrm_dump("xrm-missing", db, "prog.missing", "Prog.Missing");

    XrmQuark q = XrmStringToQuark("prog.title");
    out_str("xrm-quark-string", XrmQuarkToString(q));
    out_long("xrm-quark-roundtrip", XrmStringToQuark("prog.title") == q);
    out_long("xrm-quark-unique", XrmStringToQuark("unique.key") ==
             XrmStringToQuark("unique.key"));
    out_long("xrm-quark-case", XrmStringToQuark("Prog.Title") == q);

    XrmQuark qlist[8];
    XrmStringToQuarkList("one.two.three", qlist);
    printf("xrm-quarklist=");
    for (int i = 0; i < 4 && qlist[i] != NULLQUARK; i++)
        printf("%s%s", i ? "," : "", XrmQuarkToString(qlist[i]));
    putchar('\n');

    XrmBinding bindings[8];
    XrmQuark quarks[8];
    const char *binding_specs[] = { "a*b.c", "*x.y*z", "a*b*c.d*e" };
    for (size_t bi = 0; bi < sizeof binding_specs / sizeof binding_specs[0]; bi++) {
        XrmStringToBindingQuarkList(binding_specs[bi], bindings, quarks);
        printf("xrm-binding-list.%zu=", bi);
        for (int i = 0; i < 8 && quarks[i] != NULLQUARK; i++) {
            if (i) putchar(',');
            printf("%s:%s", bindings[i] == XrmBindTightly ? "tight" : "loose",
                   XrmQuarkToString(quarks[i]));
        }
        putchar('\n');
    }

    XrmPutLineResource(&db, "prog.added: yes");
    xrm_dump("xrm-added", db, "prog.added", "Prog.Added");
    XrmPutStringResource(&db, "prog.str", "value with spaces");
    xrm_dump("xrm-putstr", db, "prog.str", "Prog.Str");
    XrmValue typed = { 6, (XPointer)"typed" };
    XrmPutResource(&db, "prog.res", "String", &typed);
    xrm_dump("xrm-putres", db, "prog.res", "Prog.Res");

    XrmOptionDescRec opts[] = {
        { (char *)"-bg",  (char *)"*background", XrmoptionSepArg,    NULL },
        { (char *)"-fg",  (char *)"*foreground", XrmoptionStickyArg, NULL },
        { (char *)"-rv",  (char *)"*reverse",    XrmoptionNoArg,     "true" },
        { (char *)"-xrm", NULL,                  XrmoptionResArg,    NULL },
        { (char *)"-skip1", NULL,                XrmoptionSkipArg,   NULL },
        { (char *)"-skipn", NULL,                XrmoptionSkipNArgs, (XPointer)2 },
        { (char *)"-isarg", (char *)"*flag",     XrmoptionIsArg,     NULL },
        { (char *)"--",   NULL,                  XrmoptionSkipLine,  NULL },
    };
    char *argv[] = {
        (char *)"prog", (char *)"-bg", (char *)"navy", (char *)"-fgyellow",
        (char *)"-rv", (char *)"-xrm", (char *)"prog.title: via-xrm",
        (char *)"-skip1", (char *)"ignored", (char *)"-skipn", (char *)"a",
        (char *)"b", (char *)"-isarg", (char *)"positional",
        (char *)"--", (char *)"-bg", (char *)"afterdash"
    };
    int argc = (int)(sizeof argv / sizeof argv[0]);
    XrmDatabase cmd = NULL;
    XrmParseCommand(&cmd, opts, (int)(sizeof opts / sizeof opts[0]),
                    "prog", &argc, argv);
    check("xrm-command-db", cmd != NULL);
    xrm_dump("xrm-cmd-bg", cmd, "prog.background", "Prog.Background");
    xrm_dump("xrm-cmd-fg", cmd, "prog.foreground", "Prog.Foreground");
    xrm_dump("xrm-cmd-reverse", cmd, "prog.reverse", "Prog.Reverse");
    xrm_dump("xrm-cmd-title", cmd, "prog.title", "Prog.Title");
    xrm_dump("xrm-cmd-flag", cmd, "prog.flag", "Prog.Flag");
    printf("xrm-cmd-argc=%d\n", argc);
    printf("xrm-cmd-argv=");
    for (int i = 0; i < argc; i++) printf("%s %s", i ? "," : "", argv[i]);
    putchar('\n');

    XrmDatabase merged = XrmGetStringDatabase("prog.title: second\nprog.only2: two\n");
    XrmCombineDatabase(merged, &db, False);
    xrm_dump("xrm-combined-title", db, "prog.title", "Prog.Title");
    xrm_dump("xrm-combined-only2", db, "prog.only2", "Prog.Only2");
    XrmCombineDatabase(cmd, &db, True);
    xrm_dump("xrm-combined-title2", db, "prog.title", "Prog.Title");
    out_str("xrm-locale", XrmLocaleOfDatabase(db));
    out_long("xrm-perm-quark", XrmPermStringToQuark("perm.quark") ==
             XrmStringToQuark("perm.quark"));
    out_str("xrm-null-quark", XrmQuarkToString(NULLQUARK));

    /* Quark-list lookup, search lists and search-resource queries. */
    XrmQuark qnames[8], qclasses[8];
    XrmStringToQuarkList("prog.background", qnames);
    XrmStringToQuarkList("Prog.Background", qclasses);
    XrmRepresentation qtype = NULLQUARK;
    XrmValue qval;
    qval.addr = NULL; qval.size = 0;
    Bool qok = XrmQGetResource(db, qnames, qclasses, &qtype, &qval);
    printf("xrm-qget=%d,%s,", qok, XrmQuarkToString(qtype));
    if (qok && qval.addr && qval.size) {
        for (size_t i = 0; i < qval.size && ((const char *)qval.addr)[i]; i++)
            putchar(((const char *)qval.addr)[i]);
    }
    putchar('\n');
    XrmHashTable slist[16];
    memset(slist, 0, sizeof slist);
    Bool slok = XrmQGetSearchList(db, qnames, qclasses, slist, 16);
    qtype = NULLQUARK;
    qval.addr = NULL; qval.size = 0;
    Bool srok = slok && XrmQGetSearchResource(slist, qnames[0], qclasses[0],
                                              &qtype, &qval);
    printf("xrm-qsearch=%d,%d,%s\n", slok, srok,
           qtype ? XrmQuarkToString(qtype) : "(null)");

    /* File database loading (including %include-free comment/continuation
     * parsing) uses the same parser entry point as the string database. */
    char tmpl[] = "/tmp/mw-diff-xrm-XXXXXX";
    int tfd = mkstemp(tmpl);
    if (tfd >= 0) {
        const char file_spec[] =
            "! comment\n"
            "file.title: From File\n"
            "file.count: 42\n"
            "file*level: deep\n";
        const char *wp = file_spec;
        size_t wleft = sizeof file_spec - 1;
        while (wleft) {
            ssize_t n = write(tfd, wp, wleft);
            if (n <= 0) break;
            wp += n; wleft -= (size_t)n;
        }
        close(tfd);
        XrmDatabase fdb = XrmGetFileDatabase(tmpl);
        check("xrm-file-db", fdb != NULL);
        xrm_dump("xrm-file-title", fdb, "file.title", "File.Title");
        xrm_dump("xrm-file-count", fdb, "file.count", "File.Count");
        xrm_dump("xrm-file-level", fdb, "file.other.level", "File.Other.Level");
        if (fdb) XrmDestroyDatabase(fdb);
        unlink(tmpl);
    } else {
        printf("FAIL xrm-file-db\n");
    }

    XrmDestroyDatabase(db);
}

static void check_geometry(void)
{
    const char *cases[] = {
        "100x200+10+20", "100x200-10-20", "+10-20", "x200+5+6",
        "100x200", "bad", "100x+10+10", "100x200+10+20junk", "",
        "0x0+0+0", "10x20-5+7", "x+0+0", "x-1-2", "100x200+10-20",
        " 100x200+1+2", "100x200+1+2 ", "100X200+1+2", "100x200+1-0",
        "100x200++1+2", "100x200+1+2+3", "-10x-20-1-2", "1x1+65535+65535"
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int x = -1, y = -1;
        unsigned int w = 0, h = 0;
        int mask = XParseGeometry(cases[i], &x, &y, &w, &h);
        printf("geom.%zu=%d,%d,%d,%u,%u\n", i, mask, x, y, w, h);
    }
}

static void check_keysyms(void)
{
    const char *names[] = {
        "a", "A", "Return", "BackSpace", "space", "Tab", "Escape",
        "F1", "F35", "Left", "Right", "NoSuchKeysymName", "",
        "eacute", "EuroSign", "XF86AudioPlay", "ISO_Left_Tab", "Shift_L",
        "Control_L", "Num_Lock", "Prior", "Next", "KP_Enter", "U+00e9",
        "U+20ac", "U+1F600", "U+e9", "U+110000", "dead_acute",
        "Multi_key", "Mode_switch", "XF86AudioRaiseVolume", "Greek_alpha",
        "Cyrillic_ya", "KP_Home", "XF86Back", "U+0000", "U+007f", "U+00a0",
        "U+00a1", "XK_a", "0x61", "0X41", "0x4A", "U00e9", "U20ac",
        "U1F600", "U0000a0", "U00010000", "U00010ffff"
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        KeySym ks = XStringToKeysym(names[i]);
        const char *back = XKeysymToString(ks);
        printf("keysym.%zu=0x%lx:%s\n", i, (unsigned long)ks,
               back ? back : "(null)");
    }
    KeySym lower = 0, upper = 0;
    XConvertCase(XK_a, &lower, &upper);
    printf("case.a=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_A, &lower, &upper);
    printf("case.A=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_Return, &lower, &upper);
    printf("case.Return=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_1, &lower, &upper);
    printf("case.1=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_space, &lower, &upper);
    printf("case.space=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    const KeySym case_syms[] = {
        XK_agrave, XK_Agrave, XK_ssharp, XK_ntilde, XK_Ntilde,
        XK_ydiaeresis, XK_adiaeresis, XK_section, XK_Greek_alpha,
        XK_Cyrillic_ya, XK_eacute, XK_Eacute, XK_question, XK_exclam
    };
    for (size_t i = 0; i < sizeof case_syms / sizeof case_syms[0]; i++) {
        XConvertCase(case_syms[i], &lower, &upper);
        printf("case.extra.%zu=0x%lx:0x%lx,0x%lx\n", i,
               (unsigned long)case_syms[i], (unsigned long)lower,
               (unsigned long)upper);
    }
    XConvertCase(0x010000e9, &lower, &upper);
    printf("case.latin1=0x%lx,0x%lx\n", (unsigned long)lower,
           (unsigned long)upper);
    const KeySym ucs_syms[] = {
        XK_a, XK_Return, XK_BackSpace, XK_EuroSign, XK_Greek_alpha,
        XK_Cyrillic_A, 0x010000e9, 0x0101f600, 0x01000000
    };
    printf("keysym.ucs4=");
    for (size_t i = 0; i < sizeof ucs_syms / sizeof ucs_syms[0]; i++)
        printf("%s%u", i ? "," : "", KeySymToUcs4(ucs_syms[i]));
    putchar('\n');
    const KeySym unicode_syms[] = {
        0x01000000UL, 0x01000001UL, 0x010000ffUL, 0x01000100UL,
        0x0100ffffUL, 0x01010000UL, 0x01010001UL, 0x01020acUL,
        0x010fffffUL, 0x0110ffffUL, 0x01110000UL
    };
    for (size_t i = 0; i < sizeof unicode_syms / sizeof unicode_syms[0]; i++) {
        const char *back = XKeysymToString(unicode_syms[i]);
        printf("keysym.unicode.%zu=0x%lx:%s\n", i,
               (unsigned long)unicode_syms[i], back ? back : "(null)");
    }
    const char *mods = XSetLocaleModifiers("@im=diff-test");
    out_str("locale-mods.set", mods);
    mods = XSetLocaleModifiers(NULL);
    out_str("locale-mods.query", mods);
    mods = XSetLocaleModifiers("");
    out_str("locale-mods.default", mods);
}

static void check_textprops(void)
{
    char *list1[] = { (char *)"first", (char *)"second line", (char *)"" };
    XTextProperty tp;
    memset(&tp, 0, sizeof tp);
    Status ok = XStringListToTextProperty(list1, 3, &tp);
    printf("text-props.ok=%d count=%lu format=%d encoding=%lu\n",
           ok, (unsigned long)tp.nitems, tp.format, (unsigned long)tp.encoding);
    printf("text-props.value=");
    for (size_t i = 0; i < tp.nitems; i++) {
        unsigned char c = tp.value[i];
        if (c >= 32 && c < 127 && c != '\\') putchar((char)c);
        else printf("\\x%02x", c);
    }
    putchar('\n');
    char **strs = NULL;
    int count = -1;
    Status back = XTextPropertyToStringList(&tp, &strs, &count);
    printf("text-props.back=%d count=%d\n", back, count);
    if (back) {
        for (int i = 0; i < count; i++) {
            printf("text-props.item%d=", i);
            if (strs[i]) {
                for (const unsigned char *p = (const unsigned char *)strs[i]; *p; p++) {
                    if (*p >= 32 && *p < 127 && *p != '\\') putchar((char)*p);
                    else printf("\\x%02x", *p);
                }
            } else printf("(null)");
            putchar('\n');
        }
        XFreeStringList(strs);
    }
    if (tp.value) XFree(tp.value);

    /* Empty list */
    memset(&tp, 0, sizeof tp);
    ok = XStringListToTextProperty(NULL, 0, &tp);
    printf("text-props.empty=%d count=%lu\n", ok, (unsigned long)tp.nitems);
    if (tp.value) XFree(tp.value);

    /* NULL list element must fail cleanly. */
    char *bad[] = { (char *)"ok", NULL };
    memset(&tp, 0, sizeof tp);
    ok = XStringListToTextProperty(bad, 2, &tp);
    printf("text-props.bad=%d\n", ok);
    if (ok && tp.value) XFree(tp.value);
}

static void check_allocators(void)
{
    XSizeHints *sh = XAllocSizeHints();
    XWMHints *wh = XAllocWMHints();
    XClassHint *ch = XAllocClassHint();
    XIconSize *is = XAllocIconSize();
    printf("alloc=%d%d%d%d\n", sh != NULL, wh != NULL, ch != NULL, is != NULL);
    if (sh) { sh->flags = PPosition | PSize; sh->x = 1; XFree(sh); }
    if (wh) { wh->flags = InputHint; wh->input = True; XFree(wh); }
    if (ch) { ch->res_name = (char *)"res"; ch->res_class = (char *)"Cls"; XFree(ch); }
    if (is) { is->min_width = 1; XFree(is); }
}


struct enum_state {
    char *items[64];
    int count;
};

static Bool enum_collect(XrmDatabase *db, XrmBindingList bindings,
                         XrmQuarkList quarks, XrmRepresentation *type,
                         XrmValue *value, XPointer closure)
{
    (void)db;
    struct enum_state *st = (struct enum_state *)closure;
    if (st->count >= 64) return False;
    char buf[512];
    size_t off = 0;
    for (int i = 0; quarks && quarks[i] != NULLQUARK && off + 8 < sizeof buf; i++) {
        if (i > 0) buf[off++] = bindings[i] == XrmBindTightly ? '.' : '*';
        const char *q = XrmQuarkToString(quarks[i]);
        if (!q) q = "?";
        int n = snprintf(buf + off, sizeof buf - off, "%s", q);
        if (n > 0) off += (size_t)n;
        if (off >= sizeof buf) off = sizeof buf - 1;
    }
    if (type) {
        const char *tn = XrmQuarkToString(*type);
        snprintf(buf + off, sizeof buf - off, ":%s=",
                 tn ? tn : "(null)");
        off = strlen(buf);
    }
    if (value && value->addr && off + 1 < sizeof buf) {
        size_t n = value->size;
        if (n > sizeof buf - off - 1) n = sizeof buf - off - 1;
        for (size_t i = 0; i < n; i++) {
            unsigned char c = ((const unsigned char *)value->addr)[i];
            if (off + 3 >= sizeof buf) break;
            if (c >= 32 && c < 127 && c != '\\') buf[off++] = (char)c;
            else {
                snprintf(buf + off, sizeof buf - off, "\\x%02x", c);
                off += 4;
            }
        }
    }
    buf[off] = 0;
    st->items[st->count] = strdup(buf);
    if (st->items[st->count]) st->count++;
    return False;
}

static int cmp_strptr(const void *a, const void *b)
{
    const char *const *sa = a, *const *sb = b;
    return strcmp(*sa, *sb);
}

static int cmp_cstr_row(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static void check_xrm_extra(void)
{
    XrmDatabase db = XrmGetStringDatabase(
        "extra.one: 1\nextra.two: 2\nextra*sub.three: 3\n");
    XrmBinding binds[8];
    XrmQuark quarks[8];
    XrmStringToBindingQuarkList("extra*tight.put", binds, quarks);
    XrmValue v = { 5, (XPointer)"hello" };
    XrmQPutResource(&db, binds, quarks, XrmStringToQuark("String"), &v);
    xrm_dump("xrm-qput", db, "extra.tight.put", "Extra.Tight.Put");
    XrmStringToBindingQuarkList("extra*loose.put", binds, quarks);
    XrmQPutStringResource(&db, binds, quarks, "loose-value");
    xrm_dump("xrm-qputstr", db, "extra.loose.put", "Extra.Loose.Put");

    XrmDatabase more = XrmGetStringDatabase(
        "extra.merge: merged\nextra.dup: from-more\n");
    XrmMergeDatabases(more, &db);
    xrm_dump("xrm-merge.dup", db, "extra.dup", "Extra.Dup");
    xrm_dump("xrm-merge.new", db, "extra.merge", "Extra.Merge");

    XrmQuark pn_arr[2] = { XrmStringToQuark("extra"), NULLQUARK };
    XrmQuark pc_arr[2] = { XrmStringToQuark("Extra"), NULLQUARK };
    XrmNameList pn = pn_arr;
    XrmClassList pc = pc_arr;
    struct enum_state st;
    memset(&st, 0, sizeof st);
    Bool eok = XrmEnumerateDatabase(db, pn, pc, XrmEnumAllLevels,
                                    enum_collect, (XPointer)&st);
    qsort(st.items, (size_t)st.count, sizeof st.items[0], cmp_strptr);
    printf("xrm-enum.all=%d,%d\n", eok != 0, st.count);
    for (int i = 0; i < st.count; i++) {
        printf("xrm-enum.item.%d=%s\n", i, st.items[i]);
        free(st.items[i]);
    }
    struct enum_state st2;
    memset(&st2, 0, sizeof st2);
    eok = XrmEnumerateDatabase(db, pn, pc, XrmEnumOneLevel,
                               enum_collect, (XPointer)&st2);
    qsort(st2.items, (size_t)st2.count, sizeof st2.items[0], cmp_strptr);
    printf("xrm-enum.one=%d,%d\n", eok != 0, st2.count);
    for (int i = 0; i < st2.count; i++) {
        printf("xrm-enum.oneitem.%d=%s\n", i, st2.items[i]);
        free(st2.items[i]);
    }

    /* Binding/quark list parser corner cases. */
    const char *edges[] = {
        "*leading.dot", ".dot.leading", "a..b", "a**b", "trailing.",
        "trailing*", "a.b*c.d", "Mixed.CASE.name", "a:b", "a b.c",
        "a*", ".", "*", "..", "**", "a.*", "a*.", "a..", "a**", ".a",
        "*a", ".*", "*.", "a.b.", "a.b*", "a..b.", "a*b*.", "", "a"
    };
    for (size_t i = 0; i < sizeof edges / sizeof edges[0]; i++) {
        XrmBinding bl[16];
        XrmQuark ql[16];
        memset(bl, 0, sizeof bl);
        memset(ql, 0, sizeof ql);
        XrmStringToBindingQuarkList(edges[i], bl, ql);
        printf("xrm-edge.%zu=", i);
        for (int k = 0; k < 16 && ql[k] != NULLQUARK; k++) {
            const char *qs = XrmQuarkToString(ql[k]);
            printf("%s%s:%s", k ? "," : "",
                   bl[k] == XrmBindTightly ? "tight" : "loose",
                   qs ? qs : "(null)");
        }
        XrmQuark qonly[16];
        memset(qonly, 0, sizeof qonly);
        XrmStringToQuarkList(edges[i], qonly);
        printf("|q=");
        for (int k = 0; k < 16 && qonly[k] != NULLQUARK; k++) {
            const char *qs = XrmQuarkToString(qonly[k]);
            printf("%s%s", k ? "," : "", qs ? qs : "(null)");
        }
        putchar('\n');
    }

    /* XrmPutFileDatabase output format. */
    char path[] = "/tmp/mw-diff-res-XXXXXX";
    int fd = mkstemp(path);
    if (fd >= 0) {
        close(fd);
        unlink(path);
        XrmPutFileDatabase(db, path);
        FILE *f = fopen(path, "rb");
        if (f) {
            char lines[64][512];
            int li = 0;
            while (li < 64 && fgets(lines[li], sizeof lines[li], f)) li++;
            qsort(lines, (size_t)li, sizeof lines[0], cmp_cstr_row);
            for (int i = 0; i < li; i++)
                out_str("xrm-file.line", lines[i]);
            printf("xrm-file.lines=%d\n", li);
            fclose(f);
        } else printf("xrm-file.open=0\n");
        unlink(path);
    } else printf("xrm-file.open=-1\n");

    XrmDestroyDatabase(db);
}

static void check_regions_extra(void)
{
    Region r = XCreateRegion();
    XRectangle a = { 5, 6, 10, 20 };
    int ur = XUnionRectWithRegion(&a, r, r);
    XRectangle clip;
    memset(&clip, 0, sizeof clip);
    XClipBox(r, &clip);
    printf("region-extra.unionrect=%d,%d,%d,%u,%u\n", ur, clip.x, clip.y,
           clip.width, clip.height);
    printf("region-extra.rectin=%d,%d,%d,%d,%d\n",
           XRectInRegion(r, 5, 6, 10, 20),
           XRectInRegion(r, 4, 6, 10, 20),
           XRectInRegion(r, 5, 6, 11, 20),
           XRectInRegion(r, 20, 30, 0, 0),
           XRectInRegion(r, 100, 100, 5, 5));
    XPoint two[2] = { { 0, 0 }, { 10, 10 } };
    Region rp = XPolygonRegion(two, 2, WindingRule);
    printf("region-extra.poly2=%d,%d\n", rp != NULL,
           rp ? XEmptyRegion(rp) : -1);
    if (rp) XDestroyRegion(rp);
    Region empty = XCreateRegion();
    memset(&clip, 0x5a, sizeof clip);
    XClipBox(empty, &clip);
    printf("region-extra.emptybox=%d,%d,%u,%u\n", clip.x, clip.y,
           clip.width, clip.height);
    XUnionRegion(r, empty, r);
    printf("region-extra.aliasunion=%d,%d\n", XPointInRegion(r, 6, 7),
           XPointInRegion(r, 0, 0));
    XSubtractRegion(r, r, r);
    printf("region-extra.aliassub=%d\n", XEmptyRegion(r));
    XOffsetRegion(r, -100, -100);
    printf("region-extra.offsetempty=%d\n", XEmptyRegion(r));
    XDestroyRegion(empty);
    XDestroyRegion(r);
    Region gr = XCreateRegion();
    XRectangle grr = { -20, -10, 30, 20 };
    XUnionRectWithRegion(&grr, gr, gr);
    XShrinkRegion(gr, -5, -3);
    XClipBox(gr, &clip);
    printf("region-extra.grow=%d,%d,%u,%u\n", clip.x, clip.y,
           clip.width, clip.height);
    XDestroyRegion(gr);
}

static void check_textprops_extra(void)
{
    /* XTextPropertyToStringList rejects non-STRING encodings. */
    unsigned char val[4] = { 'a', 'b', 'c', 'd' };
    XTextProperty tp;
    memset(&tp, 0, sizeof tp);
    tp.value = val;
    tp.encoding = (Atom)(XA_STRING + 1);
    tp.format = 8;
    tp.nitems = 4;
    char **list = NULL;
    int count = -1;
    Status s = XTextPropertyToStringList(&tp, &list, &count);
    printf("text-extra.nonstring=%d,%d,%d\n", s, list != NULL, count);
    if (list) XFreeStringList(list);

    /* XStringListToTextProperty accepts embedded empty strings. */
    char *items[] = { (char *)"", (char *)"x", (char *)"" };
    memset(&tp, 0, sizeof tp);
    s = XStringListToTextProperty(items, 3, &tp);
    printf("text-extra.empties=%d,%d,%lu\n", s, tp.format,
           (unsigned long)tp.nitems);
    list = NULL;
    count = -1;
    if (s) {
        Status back = XTextPropertyToStringList(&tp, &list, &count);
        printf("text-extra.empties-back=%d,%d", back, count);
        for (int i = 0; i < count; i++)
            printf(",[%s]", list[i] ? list[i] : "(null)");
        putchar('\n');
        if (list) XFreeStringList(list);
    }
    if (tp.value) XFree(tp.value);

    memset(&tp, 0, sizeof tp);
    tp.encoding = XA_STRING;
    tp.format = 8;
    tp.nitems = 0;
    tp.value = NULL;
    list = NULL;
    count = -1;
    s = XTextPropertyToStringList(&tp, &list, &count);
    printf("text-extra.from-empty=%d,%d,%d\n", s, count, list != NULL);
    if (list) XFreeStringList(list);

    printf("locale.supports=%d\n", XSupportsLocale() != 0);
}

int main(void)
{
    int major = 0, minor = 0;
    Status ok = XInitThreads();
    printf("init-threads=%d\n", ok != 0);
    printf("xlib-version=%d\n", XlibSpecificationRelease);
    (void)major; (void)minor;
    run_regions();
    check_xrm();
    check_geometry();
    check_keysyms();
    check_textprops();
    check_xrm_extra();
    check_regions_extra();
    check_textprops_extra();
    check_allocators();
    printf("checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}
