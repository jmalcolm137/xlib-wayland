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

    /* Edge cases: empty clipbox, zero-size rects, negative coords, grow, aliasing */
    Region e1 = XCreateRegion(), e2 = XCreateRegion();
    clip.x = 99; clip.y = 99; clip.width = 99; clip.height = 99;
    XClipBox(e1, &clip);
    printf("region-empty-clip=%d,%d,%u,%u,eq=%d\n",
           clip.x, clip.y, clip.width, clip.height, XEqualRegion(e1, e2));
    XRectangle z1 = { 10, 10, 0, 10 }, z2 = { 10, 10, 10, 0 };
    XUnionRectWithRegion(&z1, e1, e1);
    XUnionRectWithRegion(&z2, e1, e1);
    out_long("region-zero-empty", XEmptyRegion(e1));

    Region neg = XCreateRegion();
    XRectangle nr = { -20, -10, 30, 20 };
    XUnionRectWithRegion(&nr, neg, neg);
    XShrinkRegion(neg, -5, -3); /* negative shrink = grow */
    XClipBox(neg, &clip);
    printf("region-grow=%d,%d,%u,%u\n", clip.x, clip.y, clip.width, clip.height);

    Region al = XCreateRegion(), bl = XCreateRegion();
    XRectangle rA = { 0, 0, 20, 20 }, rB = { 10, 10, 20, 20 };
    XUnionRectWithRegion(&rA, al, al);
    XUnionRectWithRegion(&rB, bl, bl);
    XSubtractRegion(al, bl, al);
    XClipBox(al, &clip);
    printf("region-alias-sub=%d,%d,%u,%u,%d,%d\n", clip.x, clip.y, clip.width, clip.height,
           XPointInRegion(al, 5, 5), XPointInRegion(al, 15, 15));
    XUnionRectWithRegion(&rA, al, al);
    XIntersectRegion(al, bl, bl);
    XClipBox(bl, &clip);
    printf("region-alias-isect=%d,%d,%u,%u\n", clip.x, clip.y, clip.width, clip.height);

    XPoint pts2[] = { { 0, 0 }, { 10, 10 } };
    Region p2 = XPolygonRegion(pts2, 2, EvenOddRule);
    out_long("region-poly2-empty", p2 ? XEmptyRegion(p2) : -1);
    if (p2) XDestroyRegion(p2);
    XDestroyRegion(e1); XDestroyRegion(e2); XDestroyRegion(neg);
    XDestroyRegion(al); XDestroyRegion(bl);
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
    XrmStringToBindingQuarkList("a*b.c", bindings, quarks);
    printf("xrm-binding-list=");
    for (int i = 0; i < 4 && quarks[i] != NULLQUARK; i++) {
        if (i) putchar(',');
        printf("%s:%s", bindings[i] == XrmBindTightly ? "tight" : "loose",
               XrmQuarkToString(quarks[i]));
    }
    putchar('\n');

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

    /* Deeper Xrm: ! comments, ?, escapes, Q-API, SearchList, Unique/PermQuark, Merge */
    XrmDatabase db2 = XrmGetStringDatabase(
        "! bang comment\n"
        "a.b.c: exact\n"
        "a.?.c: qmark\n"
        "a*c: loose\n"
        "A.B.C: class_exact\n"
        "a.esc: line1\\nline2\\t\\040end\n"
        "a.bslash: foo\\\\bar\n"
    );
    xrm_dump("xrm-qmark", db2, "a.x.c", "A.X.C");
    xrm_dump("xrm-loose", db2, "a.x.y.c", "A.X.Y.C");
    xrm_dump("xrm-class", db2, "x.y.z", "A.B.C");
    xrm_dump("xrm-esc", db2, "a.esc", "A.Esc");
    xrm_dump("xrm-bslash", db2, "a.bslash", "A.Bslash");

    XrmName qnames[4] = { XrmStringToName("a"), XrmStringToName("b"), XrmStringToName("c"), NULLQUARK };
    XrmClass qclasses[4] = { XrmStringToClass("A"), XrmStringToClass("B"), XrmStringToClass("C"), NULLQUARK };
    XrmRepresentation qrep = NULLQUARK;
    XrmValue qval = { 0, NULL };
    Bool qok = XrmQGetResource(db2, qnames, qclasses, &qrep, &qval);
    printf("xrm-qget=%d,%s,%s\n", qok, qrep ? XrmQuarkToString(qrep) : "(null)",
           (qok && qval.addr) ? qval.addr : "(null)");

    XrmBinding qb[2] = { XrmBindTightly, XrmBindTightly };
    XrmQuark qq[3] = { XrmStringToQuark("qput"), XrmStringToQuark("key"), NULLQUARK };
    XrmQPutStringResource(&db2, qb, qq, "qval1");
    xrm_dump("xrm-qputstr", db2, "qput.key", "Qput.Key");
    XrmValue qv2 = { 6, (XPointer)"qval2" };
    XrmQPutResource(&db2, qb, qq, XrmStringToQuark("String"), &qv2);
    xrm_dump("xrm-qputres", db2, "qput.key", "Qput.Key");

    XrmName snames[3] = { XrmStringToName("a"), XrmStringToName("b"), NULLQUARK };
    XrmClass sclasses[3] = { XrmStringToClass("A"), XrmStringToClass("B"), NULLQUARK };
    XrmHashTable slist[16];
    Bool slok = XrmQGetSearchList(db2, snames, sclasses, slist, 16);
    Bool srok = slok && XrmQGetSearchResource(slist, XrmStringToName("c"),
                                              XrmStringToClass("C"), &qrep, &qval);
    printf("xrm-search=%d,%d,%s\n", slok, srok, (srok && qval.addr) ? qval.addr : "(null)");

    XrmQuark uq1 = XrmUniqueQuark(), uq2 = XrmUniqueQuark();
    printf("xrm-quarks=%d,%d,%d\n", uq1 != uq2,
           XrmPermStringToQuark("perm.q") == XrmStringToQuark("perm.q"),
           XrmQuarkToString(NULLQUARK) == NULL);
    out_str("xrm-locale", XrmLocaleOfDatabase(db2));

    XrmDatabase db3 = XrmGetStringDatabase("m.k: from3\n");
    XrmMergeDatabases(db3, &db2); /* destroys db3 */
    xrm_dump("xrm-merge", db2, "m.k", "M.K");

    XrmDestroyDatabase(db2);
    XrmDestroyDatabase(db);
}

static void check_geometry(void)
{
    const char *cases[] = {
        "100x200+10+20", "100x200-10-20", "+10-20", "x200+5+6",
        "100x200", "bad", "100x+10+10", "100x200+10+20junk", "",
        "=100x200+10+20", "100x200-0-0", "-0+0", "0x0+0+0", "100X200+1+2"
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
        "U03B1", "U1F600", "0xFF0D", "KP_Enter", "ISO_Left_Tab",
        "dead_acute", "VoidSymbol", "EuroSign", "Greek_alpha"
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
    XConvertCase(0x010000e9, &lower, &upper);
    printf("case.u00e9=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(0x010000c9, &lower, &upper);
    printf("case.u00c9=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(0x010003b1, &lower, &upper);
    printf("case.u03b1=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_agrave, &lower, &upper);
    printf("case.agrave=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_ssharp, &lower, &upper);
    printf("case.ssharp=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_Greek_alpha, &lower, &upper);
    printf("case.greek=0x%lx,0x%lx\n", (unsigned long)lower, (unsigned long)upper);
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

    /* Empty XTextProperty (nitems == 0, value == NULL) must succeed with 0 strings. */
    memset(&tp, 0, sizeof tp);
    tp.encoding = XA_STRING;
    tp.format = 8;
    tp.nitems = 0;
    tp.value = NULL;
    strs = NULL;
    count = -1;
    back = XTextPropertyToStringList(&tp, &strs, &count);
    printf("text-props.from-empty=%d,%d,%d\n", back, count, strs != NULL);
    if (back && strs) XFreeStringList(strs);

    /* Non-8 format must fail cleanly. */
    unsigned char raw[] = "hi";
    tp.encoding = XA_STRING;
    tp.format = 16;
    tp.nitems = 1;
    tp.value = raw;
    strs = NULL;
    count = -1;
    back = XTextPropertyToStringList(&tp, &strs, &count);
    printf("text-props.fmt16=%d\n", back);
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
    check_allocators();
    printf("checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}
