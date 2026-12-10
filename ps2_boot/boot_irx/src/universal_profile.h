/* Exact locally audited ROMVER profiles; unknown builds fail closed. */
struct og_profile { char romver[15]; uint32_t raw, sio_name; };
static const struct og_profile og_profiles[] = {
    {"0110AC20000727", 0x51a9cu, 0x4cdfcu},
    {"0120AC20000902", 0x51a9cu, 0x4cdfcu},
    {"0120EC20000902", 0x51a9cu, 0x4cdfcu},
    {"0120JC20001027", 0x51a9cu, 0x4cdfcu},
    {"0150AC20001228", 0x51a9cu, 0x4cdfcu},
    {"0150EC20001228", 0x51a9cu, 0x4cdfcu},
    {"0150JC20010118", 0x51a9cu, 0x4cdfcu},
    {"0160AC20010427", 0x5219cu, 0x4d4fcu},
    {"0160AC20010704", 0x5219cu, 0x4d4fcu},
    {"0160AC20011004", 0x5219cu, 0x4d4fcu},
    {"0160EC20010704", 0x5219cu, 0x4d4fcu},
    {"0160EC20011004", 0x5219cu, 0x4d4fcu},
    {"0160HC20010730", 0x5219cu, 0x4d4fcu},
    {"0160JC20010427", 0x5219cu, 0x4d4fcu},
    {"0160JC20011004", 0x5219cu, 0x4d4fcu},
    {"0160AC20020207", 0x5229cu, 0x4d5fcu},
    {"0160EC20020319", 0x5229cu, 0x4d5fcu},
    {"0160EC20020426", 0x5229cu, 0x4d5fcu},
    {"0160HC20020426", 0x5229cu, 0x4d5fcu},
    {"0160JC20020426", 0x5229cu, 0x4d5fcu},
    {"0170AC20030325", 0x5355cu, 0x4ecfcu},
    {"0170EC20030227", 0x5355cu, 0x4ecfcu},
    {"0170JC20030206", 0x5355cu, 0x4ecfcu},
    {"0190AC20030623", 0x53a5cu, 0x4f1fcu},
    {"0190AC20040329", 0x53a5cu, 0x4f1fcu},
    {"0190CC20030623", 0x53a5cu, 0x4f1fcu},
    {"0190EC20030623", 0x53a5cu, 0x4f1fcu},
    {"0190EC20030822", 0x53a5cu, 0x4f1fcu},
    {"0190HC20030623", 0x53a5cu, 0x4f1fcu},
    {"0190JC20030623", 0x53a5cu, 0x4f1fcu},
    {"0190JC20030822", 0x53a5cu, 0x4f1fcu},
    {"0200AC20040614", 0x53d5cu, 0x4f4fcu},
    {"0200EC20040614", 0x53d5cu, 0x4f4fcu},
    {"0200HC20040614", 0x53d5cu, 0x4f4fcu},
    {"0200JC20040614", 0x53d5cu, 0x4f4fcu},
    {"0220AC20050620", 0x53e5cu, 0x4f5fcu},
    {"0220AC20060210", 0x53e5cu, 0x4f5fcu},
    {"0220AC20060905", 0x53e5cu, 0x4f5fcu},
    {"0220EC20050620", 0x53e5cu, 0x4f5fcu},
    {"0220EC20060210", 0x53e5cu, 0x4f5fcu},
    {"0220EC20060905", 0x53e5cu, 0x4f5fcu},
    {"0220HC20050620", 0x53e5cu, 0x4f5fcu},
    {"0220HC20060210", 0x53e5cu, 0x4f5fcu},
    {"0220HC20060905", 0x53e5cu, 0x4f5fcu},
    {"0220JC20050620", 0x53e5cu, 0x4f5fcu},
    {"0220JC20060210", 0x53e5cu, 0x4f5fcu},
    {"0220JC20060905", 0x53e5cu, 0x4f5fcu},
    {"0230AC20080220", 0x53e5cu, 0x4f5fcu},
    {"0230EC20080220", 0x53e5cu, 0x4f5fcu},
    {"0230HC20080220", 0x53e5cu, 0x4f5fcu},
    {"0230JC20080220", 0x53e5cu, 0x4f5fcu},
    {"0250EC20100415", 0x53e5cu, 0x4f5fcu},
    {"0250JC20100415", 0x53e5cu, 0x4f5fcu},
};
static uint32_t og_raw, og_sio_name;
static int og_init_profile(void) {
    const volatile uint8_t *rom = (const volatile uint8_t *)0xbfc00000u;
    const volatile uint8_t *ver = rom + 0x7ff00u;
    if (ver[0] != '0') {
        uint32_t a = *(const volatile uint32_t *)(rom+0x275c);
        uint32_t b = *(const volatile uint32_t *)(rom+0x276c);
        uint32_t off = 0x2740u + a + ((b+15u)&~15u);
        if (off > 0x400000u-14u) return 0;
        ver = rom+off;
    }
    for (unsigned i=0; i<sizeof(og_profiles)/sizeof(og_profiles[0]); ++i) {
        unsigned j=0;
        while (j<14 && ver[j]==(uint8_t)og_profiles[i].romver[j]) ++j;
        if (j==14) { og_raw=og_profiles[i].raw; og_sio_name=og_profiles[i].sio_name; return 1; }
    }
    return 0;
}
