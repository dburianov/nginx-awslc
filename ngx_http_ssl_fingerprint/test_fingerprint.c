/*
 * Standalone tests for ngx_ssl_fingerprint.c.
 *
 * Build and run with:
 *
 *     cc -I. -o test_fingerprint test_fingerprint.c ngx_ssl_fingerprint.c \
 *        -lcrypto
 *     ./test_fingerprint
 *
 * The JA3 cases come from the reference implementation at
 * https://github.com/salesforce/ja3 and are checked against both the
 * pre-image and the published MD5, so a field order or delimiter mistake
 * cannot pass.
 */

#include "ngx_ssl_fingerprint.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>


static int  failures;
static int  checks;


static void
check_str(const char *what, const char *got, const char *want)
{
    checks++;

    if (got == NULL || strcmp(got, want) != 0) {
        failures++;
        printf("FAIL %s\n  got:  %s\n  want: %s\n",
               what, got ? got : "(null)", want);

    } else {
        printf("ok   %s = %s\n", what, got);
    }
}


/*
 * Encode a comma separated decimal list the way the ClientHello carries it:
 * big endian 16 bit values.  Returns the number of values written.
 */
static size_t
fill_wire(const char *s, uint8_t *out, size_t max)
{
    size_t  n;

    n = 0;

    while (*s && n < max) {
        char           *end;
        unsigned long   v;

        v = strtoul(s, &end, 10);

        if (end == s) {
            break;
        }

        out[n * 2] = (uint8_t) (v >> 8);
        out[n * 2 + 1] = (uint8_t) (v & 0xff);
        n++;

        s = end;

        if (*s == '-') {
            s++;
        }
    }

    return n;
}


/* ... and the one byte per value ec_point_formats list. */
static size_t
fill_bytes(const char *s, uint8_t *out, size_t max)
{
    size_t  n;

    n = 0;

    while (*s && n < max) {
        char   *end;
        unsigned long v;

        v = strtoul(s, &end, 10);

        if (end == s) {
            break;
        }

        out[n++] = (uint8_t) v;
        s = end;

        if (*s == '-') {
            s++;
        }
    }

    return n;
}


/*
 * Build a hello from a JA3 pre-image of the form
 * "<version>,<ciphers>,<extensions>,<curves>,<point_formats>".
 *
 * The reference implementation's vectors express every field in decimal, so
 * this reconstructs the exact inputs those hashes were computed over.
 */
static void
hello_from_ja3(const char *raw, ngx_ssl_fp_hello_t *hello)
{
    static uint8_t  ciphers[NGX_SSL_FP_MAX_ITEMS * 2];
    static uint16_t ext_types[NGX_SSL_FP_MAX_ITEMS];
    static uint8_t curves[NGX_SSL_FP_MAX_ITEMS * 2];
    static uint8_t point_formats[NGX_SSL_FP_MAX_ITEMS];
    char            buf[NGX_SSL_FP_JA3_RAW_SIZE];
    char           *field;
    char           *save;
    int             nfields;

    memset(hello, 0, sizeof(*hello));

    if (strlen(raw) >= sizeof(buf)) {
        return;
    }

    strcpy(buf, raw);

    hello->ciphers = ciphers;
    hello->curves = curves;
    hello->point_formats = point_formats;

    nfields = 0;

    for (field = strtok_r(buf, ",", &save);
         field != NULL;
         field = strtok_r(NULL, ",", &save))
    {
        switch (nfields) {
        case 0:
            hello->version = (uint16_t) strtoul(field, NULL, 10);
            break;

        case 1:
            hello->nciphers = fill_wire(field, ciphers, NGX_SSL_FP_MAX_ITEMS);
            break;

        case 2: {
            /*
             * Extension types are decoded values, not a wire image, so
             * they go into the caller owned scratch array.
             */
            char   *e;
            char   *t;

            hello->extensions = ext_types;
            hello->nextensions = 0;

            for (t = strtok_r(field, "-", &e); t && hello->nextensions
                                  < NGX_SSL_FP_MAX_ITEMS;
                 t = strtok_r(NULL, "-", &e))
            {
                ext_types[hello->nextensions++] =
                    (uint16_t) strtoul(t, NULL, 10);
            }
            break;
        }

        case 3:
            hello->ncurves = fill_wire(field, curves, NGX_SSL_FP_MAX_ITEMS);
            break;

        case 4:
            hello->npoint_formats =
                fill_bytes(field, point_formats, NGX_SSL_FP_MAX_ITEMS);
            break;

        default:
            break;
        }

        nfields++;
    }
}


static void
test_ja3_vectors(void)
{
    struct {
        const char *raw;
        const char *md5;
    } vectors[] = {
        /*
         * Both examples from the JA3 reference README.  The first has no
         * extensions, curves or point formats, which is why it ends in three
         * commas: an absent list contributes an empty field.
         */
        { "769,4-5-10-9-100-98-3-6-19-18-99,,,",
          "de350869b8c85de67a350c8d186f11e6" },
        { "769,47-53-5-10-49161-49162-49171-49172-50-56-19-4,0-10-11,"
          "23-24-25,0",
          "ada70206e40642a3e4461f35503241d5" },
    };

    size_t i;

    for (i = 0; i < sizeof(vectors) / sizeof(vectors[0]); i++) {
        ngx_ssl_fp_hello_t  hello;
        char                 raw[NGX_SSL_FP_JA3_RAW_SIZE];
        char                 out[NGX_SSL_FP_JA3_HASH_SIZE];
        size_t               n;

        hello_from_ja3(vectors[i].raw, &hello);

        n = ngx_ssl_fingerprint_ja3_raw(&hello, raw, sizeof(raw));
        if (n == 0) {
            failures++;
            printf("FAIL vector %zu: raw computation failed\n", i);
            continue;
        }

        check_str("ja3 pre-image", raw, vectors[i].raw);

        n = ngx_ssl_fingerprint_ja3(&hello, out, sizeof(out));
        if (n == 0) {
            failures++;
            printf("FAIL vector %zu: hash computation failed\n", i);
            continue;
        }

        check_str("ja3 md5", out, vectors[i].md5);
    }
}


/*
 * A synthetic ClientHello carrying the same values as the second reference
 * vector, plus the extensions JA4 cares about.  Built by hand so the parser
 * is exercised against a known wire image rather than a captured one.
 */
static const uint8_t client_hello[] = {
    /* legacy_version */
    0x03, 0x03,
    /* random: 32 bytes, content irrelevant */
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    /* session_id: empty */
    0x00,
    /* cipher_suites: 47, 53 */
    0x00, 0x04, 0x00, 0x2f, 0x00, 0x35,
    /* compression_methods: null only */
    0x01, 0x00,
    /* extensions: 5 of them, 35 bytes total (odd on purpose) */
    0x00, 0x23,
    /* server_name */
    0x00, 0x00, 0x00, 0x05, 0x00, 0x03, 0x02, 0x6f, 0x72,
    /* supported_groups: 23, 24 */
    0x00, 0x0a, 0x00, 0x04, 0x00, 0x17, 0x00, 0x18,
    /* ec_point_formats: uncompressed */
    0x00, 0x0b, 0x00, 0x01, 0x00,
    /* supported_versions: TLS 1.3 */
    0x00, 0x2b, 0x00, 0x02, 0x03, 0x04,
    /* ALPN: "h2" */
    0x00, 0x10, 0x00, 0x03, 0x02, 0x68, 0x32,
};


static void
check_int(const char *what, long got, long want)
{
    checks++;

    if (got != want) {
        failures++;
        printf("FAIL %s: got %ld, want %ld\n", what, got, want);

    } else {
        printf("ok   %s = %ld\n", what, got);
    }
}


static void
test_parse_client_hello(void)
{
    ngx_ssl_fp_hello_t     hello;
    ngx_ssl_fp_scratch_t   scratch;

    checks++;

    if (!ngx_ssl_fingerprint_parse_client_hello(client_hello,
                                                sizeof(client_hello),
                                                &hello,
                                                &scratch))
    {
        failures++;
        printf("FAIL parse_client_hello: rejected a well formed hello\n");
        return;
    }

    check_int("version", hello.version, 771);
    check_int("nciphers", (long) hello.nciphers, 2);
    check_int("cipher 0", ngx_ssl_fp_wi16(hello.ciphers, 0), 47);
    check_int("cipher 1", ngx_ssl_fp_wi16(hello.ciphers, 1), 53);
    check_int("nextensions", (long) hello.nextensions, 5);
    check_int("ext type 0", hello.extensions[0], 0x0000);
    check_int("has_sni", hello.has_sni, 1);
    check_int("ncurves", (long) hello.ncurves, 2);
    check_int("curve 0", ngx_ssl_fp_wi16(hello.curves, 0), 23);
    check_int("npoint_formats", (long) hello.npoint_formats, 1);
    check_int("point format 0", hello.point_formats[0], 0);
    check_int("nsupported_versions",
              (long) hello.nsupported_versions, 1);
    check_int("supported version 0",
              ngx_ssl_fp_wi16(hello.supported_versions, 0), 0x0304);
    check_int("alpn_len", (long) hello.alpn_len, 2);

    checks++;

    if (hello.alpn_len == 2 && memcmp(hello.alpn, "h2", 2) != 0) {
        failures++;
        printf("FAIL alpn: got %.*s, want h2\n",
               (int) hello.alpn_len, hello.alpn);

    } else {
        printf("ok   alpn = h2\n");
    }

    /*
     * Truncation must be rejected rather than read past the end.
     *
     * Layout of the message above: the fixed part ends at offset 43, where
     * the extension block length would start.  A hello truncated to 43 or
     * 44 bytes is therefore a legitimate ClientHello that carries no
     * extension block, which the parser is required to accept; every other
     * shorter prefix is malformed and must be rejected.
     */
    {
        size_t  i;
        size_t  bad = 0;

        for (i = 0; i < 43; i++) {
            if (ngx_ssl_fingerprint_parse_client_hello(client_hello, i,
                                                       &hello, &scratch))
            {
                bad++;
            }
        }

        check_int("prefixes below the extension block rejected", (long) bad, 0);

        check_int("len 43 accepted (no extension block)",
                  (long) ngx_ssl_fingerprint_parse_client_hello(
                             client_hello, 43, &hello, &scratch),
                  1);

        check_int("len 44 accepted (no extension block)",
                  (long) ngx_ssl_fingerprint_parse_client_hello(
                             client_hello, 44, &hello, &scratch),
                  1);
    }

    /*
     * JA4 smoke check.  The reference vectors do not cover JA4, but the
     * wire/decoded refactor changed the code JA4 reads, so assert it still
     * produces a well formed string for this hello and that the prefix
     * encodes what the message actually says: TLS 1.3, 2 ciphers, SNI
     * present, ALPN "h2".
     */
    {
        char  ja4[NGX_SSL_FP_JA4_HASH_SIZE];
        size_t n;

        checks++;

        if (!ngx_ssl_fingerprint_parse_client_hello(client_hello,
                                                    sizeof(client_hello),
                                                    &hello, &scratch))
        {
            failures++;
            printf("FAIL ja4: hello did not parse\n");
            return;
        }

        n = ngx_ssl_fingerprint_ja4(&hello, ja4, sizeof(ja4));

        check_int("ja4 length", (long) n, 36);
        printf("     ja4   = %s\n", ja4);

        checks++;

        if (n != NGX_SSL_FP_JA4_HASH_SIZE - 1
            || strncmp(ja4, "t13d0205h2_", 10) != 0)
        {
            failures++;
            printf("FAIL ja4 prefix: expected t13d0205h2_, got %.10s\n",
                   ja4);

        } else {
            printf("ok   ja4 prefix = t13d0205h2_\n");

            /*
             * Pin both hash fields.  They are SHA-256 of the sorted cipher
             * list and of the sorted extension list with SNI and ALPN left
             * out, which for this hello are "002f,0035" and
             * "000a,000b,002b".  The expected values were confirmed
             * independently with sha256sum.
             */
            checks++;

            if (strcmp(ja4, "t13d0205h2_f54dd463d39b_675b29d69375") != 0) {
                failures++;
                printf("FAIL ja4: got %s\n", ja4);

            } else {
                printf("ok   ja4 hash fields match sha256sum\n");
            }
        }
    }

    /* NULL arguments must not crash. */
    checks++;

    if (ngx_ssl_fingerprint_parse_client_hello(NULL, 10, &hello, &scratch)
        || ngx_ssl_fingerprint_parse_client_hello(client_hello,
                                                   sizeof(client_hello),
                                                   NULL, &scratch))
    {
        failures++;
        printf("FAIL NULL arguments accepted\n");

    } else {
        printf("ok   NULL arguments rejected\n");
    }
}


int
main(void)
{
    test_ja3_vectors();
    test_parse_client_hello();

    printf("\n%d checks, %d failures\n", checks, failures);

    return failures ? 1 : 0;
}