/*
 * ngx_ssl_fingerprint.c
 *
 * JA3 and JA4 computation.  See ngx_ssl_fingerprint.h for the algorithm
 * description and ngx_http_ssl_fingerprint_module.c for how the inputs are
 * gathered from a live connection.
 */

#include "ngx_ssl_fingerprint.h"

#include <openssl/evp.h>

#include <ctype.h>
#include <stdio.h>
#include <string.h>


/* GREASE occupies 0x0A0A, 0x1A1A, ... 0xFAFA in the 16 bit fields. */
#define NGX_SSL_FP_IS_GREASE_16(v)  (((v) & 0x0f0f) == 0x0a0a)

/* ... and 0x0A in the one byte ec_point_formats field. */
#define NGX_SSL_FP_IS_GREASE_8(v)   (((v) & 0x0f) == 0x0a)

/* Extension types referenced by more than one fingerprint. */
#define NGX_SSL_FP_EXT_SERVER_NAME          0x0000
#define NGX_SSL_FP_EXT_ALPN                 0x0010


/*
 * A cursor over a caller supplied buffer that appends formatted pieces and
 * latches failure instead of overflowing.  Every push keeps the buffer NUL
 * terminated, so a partially built string is always readable.
 */
typedef struct {
    char       *out;
    char       *p;
    size_t      out_len;
    uint32_t   field;   /* number of "," separated fields written */
    uint32_t   item;    /* number of "-" separated items in the field */
    uint32_t   error;
} ngx_ssl_fp_writer_t;


static void
ngx_ssl_fp_writer_init(ngx_ssl_fp_writer_t *w, char *out, size_t out_len)
{
    w->out = out;
    w->p = out;
    w->out_len = out_len;
    w->field = 0;
    w->item = 0;
    w->error = 0;

    out[out_len - 1] = '\0';
}


static void
ngx_ssl_fp_writer_avail(ngx_ssl_fp_writer_t *w)
{
    size_t avail = w->out_len - (size_t) (w->p - w->out);

    if (w->error || avail == 0) {
        w->error = 1;
    }
}


static void
ngx_ssl_fp_writer_push(ngx_ssl_fp_writer_t *w, int n)
{
    size_t avail;

    ngx_ssl_fp_writer_avail(w);

    if (w->error) {
        return;
    }

    avail = w->out_len - (size_t) (w->p - w->out);

    if (n < 0 || (size_t) n >= avail) {
        w->error = 1;
        return;
    }

    w->p += n;
}


static void
ngx_ssl_fp_writer_str(ngx_ssl_fp_writer_t *w, const char *s)
{
    ngx_ssl_fp_writer_avail(w);

    if (w->error) {
        return;
    }

    ngx_ssl_fp_writer_push(w,
        snprintf(w->p, w->out_len - (size_t) (w->p - w->out), "%s", s));
}


static void
ngx_ssl_fp_writer_u32(ngx_ssl_fp_writer_t *w, uint32_t v, int hex)
{
    size_t avail;

    ngx_ssl_fp_writer_avail(w);

    if (w->error) {
        return;
    }

    avail = w->out_len - (size_t) (w->p - w->out);

    ngx_ssl_fp_writer_push(w,
        hex ? snprintf(w->p, avail, "%04x", (unsigned) v)
            : snprintf(w->p, avail, "%u", (unsigned) v));
}


/* Start a new "," separated field. */
static void ngx_ssl_fp_writer_item(ngx_ssl_fp_writer_t *w);


/*
 * Same as ngx_ssl_fp_writer_u16_list() but for a list that has already been
 * decoded into native 16 bit values, which is how the parser hands back the
 * extension types.
 */
static void
ngx_ssl_fp_writer_dec_list(ngx_ssl_fp_writer_t *w, const uint16_t *items,
    size_t n, int filter_grease)
{
    size_t  i;

    for (i = 0; i < n; i++) {
        if (filter_grease && NGX_SSL_FP_IS_GREASE_16(items[i])) {
            continue;
        }

        ngx_ssl_fp_writer_item(w);

        if (w->error) {
            return;
        }

        ngx_ssl_fp_writer_u32(w, items[i], 0);
    }
}


static void
ngx_ssl_fp_writer_begin_field(ngx_ssl_fp_writer_t *w)
{
    if (w->error) {
        return;
    }

    if (w->field++ != 0) {
        ngx_ssl_fp_writer_str(w, ",");
    }

    w->item = 0;
}


/* Separate an item from the previous one inside the current field. */
static void
ngx_ssl_fp_writer_item(ngx_ssl_fp_writer_t *w)
{
    if (w->error) {
        return;
    }

    if (w->item++ != 0) {
        ngx_ssl_fp_writer_str(w, "-");
    }
}


static void
ngx_ssl_fp_writer_u16_list(ngx_ssl_fp_writer_t *w, const uint8_t *items,
    size_t n, int filter_grease)
{
    size_t i;

    for (i = 0; i < n; i++) {
        uint16_t v = ngx_ssl_fp_wi16(items, i);

        if (filter_grease && NGX_SSL_FP_IS_GREASE_16(v)) {
            continue;
        }

        ngx_ssl_fp_writer_item(w);

        if (w->error) {
            return;
        }

        ngx_ssl_fp_writer_u32(w, v, 0);
    }
}


static void
ngx_ssl_fp_writer_u8_list(ngx_ssl_fp_writer_t *w, const uint8_t *items,
    size_t n, int filter_grease)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (filter_grease && NGX_SSL_FP_IS_GREASE_8(items[i])) {
            continue;
        }

        ngx_ssl_fp_writer_item(w);

        if (w->error) {
            return;
        }

        ngx_ssl_fp_writer_u32(w, items[i], 0);
    }
}


/*
 * A list of 16 bit values rendered as comma separated 4 digit hex codes.
 * JA4 hashes such lists, and sorts the first two of them.
 */
typedef struct {
    uint16_t  items[NGX_SSL_FP_MAX_ITEMS];
    size_t    n;
    int       error;
} ngx_ssl_fp_list_t;


static int
ngx_ssl_fp_list_cmp(const void *a, const void *b)
{
    uint16_t x = *(const uint16_t *) a;
    uint16_t y = *(const uint16_t *) b;

    return (x > y) - (x < y);
}


static void
ngx_ssl_fp_list_sort(ngx_ssl_fp_list_t *l)
{
    qsort(l->items, l->n, sizeof(l->items[0]), ngx_ssl_fp_list_cmp);
}


/*
 * Render |l| into |out| as comma separated 4 digit lower case hex codes.
 * Returns the length written, or 0 if the list overflowed |out_len|.
 */
static size_t
ngx_ssl_fp_list_render(const ngx_ssl_fp_list_t *l, char *out, size_t out_len)
{
    char    *base;
    size_t   avail;
    size_t   i;

    if (l->error || out_len == 0) {
        return 0;
    }

    base = out;
    avail = out_len;
    out[out_len - 1] = '\0';

    for (i = 0; i < l->n; i++) {
        int n;

        if (i != 0) {
            if (avail < 2) {
                return 0;
            }

            *out++ = ',';
            avail -= 1;
        }

        n = snprintf(out, avail, "%04x", (unsigned) l->items[i]);
        if (n < 0 || (size_t) n >= avail) {
            return 0;
        }

        out += n;
        avail -= (size_t) n;
    }

    return (size_t) (out - base);
}


static int
ngx_ssl_fp_sha256(const void *data, size_t len, unsigned char out[32])
{
    EVP_MD_CTX  *ctx;
    unsigned int digest_len = 0;

    ctx = EVP_MD_CTX_new();
    if (ctx == NULL) {
        return 0;
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1
        || EVP_DigestUpdate(ctx, data, len) != 1
        || EVP_DigestFinal_ex(ctx, out, &digest_len) != 1
        || digest_len != 32)
    {
        EVP_MD_CTX_free(ctx);
        return 0;
    }

    EVP_MD_CTX_free(ctx);

    return 1;
}


static size_t
ngx_ssl_fp_hex(char *out, size_t out_len, const unsigned char *in, size_t len)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    if (out_len < len * 2) {
        return 0;
    }

    for (i = 0; i < len; i++) {
        out[i * 2] = digits[in[i] >> 4];
        out[i * 2 + 1] = digits[in[i] & 0x0f];
    }

    out[len * 2] = '\0';

    return len * 2;
}


/* Reject a ClientHello whose lists cannot fit the scratch buffers. */
static int
ngx_ssl_fp_hello_oversized(const ngx_ssl_fp_hello_t *hello)
{
    return hello->nciphers > NGX_SSL_FP_MAX_ITEMS
        || hello->nextensions > NGX_SSL_FP_MAX_ITEMS
        || hello->ncurves > NGX_SSL_FP_MAX_ITEMS
        || hello->npoint_formats > NGX_SSL_FP_MAX_ITEMS
        || hello->nsigalgs > NGX_SSL_FP_MAX_ITEMS
        || hello->nsupported_versions > NGX_SSL_FP_MAX_ITEMS;
}


/*
 * Point |out| at a big endian wire vector of 16 bit values of |len| bytes.
 * The vector is not copied: it stays where the ClientHello put it.  Returns
 * 0 on success, 1 if the vector is malformed or oversized.
 */
static int
ngx_ssl_fp_wire_u16_vector(const uint8_t *data, size_t len,
    const uint8_t **out, size_t *n)
{
    if ((len & 1) != 0 || len / 2 > NGX_SSL_FP_MAX_ITEMS) {
        return 1;
    }

    *out = data;
    *n = len / 2;

    return 0;
}


size_t
ngx_ssl_fingerprint_ja3_raw(const ngx_ssl_fp_hello_t *hello, char *out,
    size_t out_len)
{
    ngx_ssl_fp_writer_t  w;

    if (hello == NULL || out == NULL || out_len == 0) {
        return 0;
    }

    if (ngx_ssl_fp_hello_oversized(hello)) {
        return 0;
    }

    ngx_ssl_fp_writer_init(&w, out, out_len);

    /*
     * Five fields, in this order: client version, cipher suites, extension
     * types, supported groups and EC point formats.  A list that the client
     * did not send contributes an empty field, so the string can legitimately
     * end in one or more commas.
     */
    ngx_ssl_fp_writer_begin_field(&w);
    ngx_ssl_fp_writer_u32(&w, hello->version, 0);

    ngx_ssl_fp_writer_begin_field(&w);
    ngx_ssl_fp_writer_u16_list(&w, hello->ciphers, hello->nciphers, 1);

    ngx_ssl_fp_writer_begin_field(&w);
    ngx_ssl_fp_writer_dec_list(&w, hello->extensions,
                               hello->nextensions, 1);

    ngx_ssl_fp_writer_begin_field(&w);
    ngx_ssl_fp_writer_u16_list(&w, hello->curves, hello->ncurves, 1);

    ngx_ssl_fp_writer_begin_field(&w);
    ngx_ssl_fp_writer_u8_list(&w, hello->point_formats,
                              hello->npoint_formats, 1);

    if (w.error) {
        return 0;
    }

    return (size_t) (w.p - w.out);
}


size_t
ngx_ssl_fingerprint_ja3(const ngx_ssl_fp_hello_t *hello, char *out,
    size_t out_len)
{
    char              raw[NGX_SSL_FP_JA3_RAW_SIZE];
    EVP_MD_CTX       *ctx;
    unsigned char     digest[EVP_MAX_MD_SIZE];
    unsigned int      digest_len = 0;
    size_t            raw_len;

    if (out == NULL || out_len < NGX_SSL_FP_JA3_HASH_SIZE) {
        return 0;
    }

    raw_len = ngx_ssl_fingerprint_ja3_raw(hello, raw, sizeof(raw));
    if (raw_len == 0) {
        return 0;
    }

    ctx = EVP_MD_CTX_new();
    if (ctx == NULL) {
        return 0;
    }

    if (EVP_DigestInit_ex(ctx, EVP_md5(), NULL) != 1
        || EVP_DigestUpdate(ctx, raw, raw_len) != 1
        || EVP_DigestFinal_ex(ctx, digest, &digest_len) != 1
        || digest_len != 16)
    {
        EVP_MD_CTX_free(ctx);
        return 0;
    }

    EVP_MD_CTX_free(ctx);

    return ngx_ssl_fp_hex(out, out_len, digest, digest_len);
}


/* The two character rendering of a TLS version in the JA4 prefix. */
static const char *
ngx_ssl_fp_version_str(uint16_t v)
{
    switch (v) {
    case 0x0304: return "13";
    case 0x0303: return "12";
    case 0x0302: return "11";
    case 0x0301: return "10";
    case 0x0300: return "s3";
    case 0x0002: return "s2";
    case 0xfefd: return "d1";
    case 0xfefc: return "d2";
    case 0xfefb: return "d3";
    default:     return "00";
    }
}


/*
 * JA4 reports the version from supported_versions (0x002b) when the client
 * sent it, taking the highest value offered, and falls back to the legacy
 * client_version field otherwise.  The handshake record version is never used.
 */
static uint16_t
ngx_ssl_fp_ja4_version(const ngx_ssl_fp_hello_t *hello)
{
    size_t    i;
    uint16_t  best;

    best = 0;

    for (i = 0; i < hello->nsupported_versions; i++) {
        uint16_t v = ngx_ssl_fp_wi16(hello->supported_versions, i);

        if (NGX_SSL_FP_IS_GREASE_16(v)) {
            continue;
        }

        if (v > best) {
            best = v;
        }
    }

    if (best != 0) {
        return best;
    }

    return hello->version;
}


/*
 * The first and last alphanumeric characters of the first ALPN value, for
 * example "h2" for h2 and "h1" for http/1.1.  A single character value is
 * repeated, and a client that sent no ALPN yields "00".
 */
static void
ngx_ssl_fp_ja4_alpn(const ngx_ssl_fp_hello_t *hello, char out[3])
{
    size_t  i;
    int     first;
    int     last;

    out[0] = '0';
    out[1] = '0';
    out[2] = '\0';

    if (hello->alpn == NULL || hello->alpn_len == 0) {
        return;
    }

    first = -1;
    last = -1;

    for (i = 0; i < hello->alpn_len; i++) {
        if (!isalnum((unsigned char) hello->alpn[i])) {
            continue;
        }

        if (first < 0) {
            first = (int) hello->alpn[i];
        }

        last = (int) hello->alpn[i];
    }

    if (first < 0) {
        return;
    }

    out[0] = (char) first;
    out[1] = (char) last;
}


/* Count the non GREASE entries of a 16 bit list, capped at 99. */
static uint32_t
ngx_ssl_fp_count_dec(const uint16_t *items, size_t n)
{
    uint32_t  count = 0;
    size_t    i;

    for (i = 0; i < n && count < 99; i++) {
        if (!NGX_SSL_FP_IS_GREASE_16(items[i])) {
            count++;
        }
    }

    return count;
}


static uint32_t
ngx_ssl_fp_count_2(const uint8_t *items, size_t n)
{
    size_t        i;
    uint32_t     count;

    count = 0;

    for (i = 0; i < n && count < 99; i++) {
        if (!NGX_SSL_FP_IS_GREASE_16(ngx_ssl_fp_wi16(items, i))) {
            count++;
        }
    }

    return count;
}


/*
 * Collect the extension types that go into the JA4 extension hash: every
 * non GREASE extension except SNI and ALPN, which the prefix already carries.
 */
static void
ngx_ssl_fp_ja4_ext_list(const ngx_ssl_fp_hello_t *hello,
    ngx_ssl_fp_list_t *out)
{
    size_t  i;

    out->n = 0;
    out->error = 0;

    for (i = 0; i < hello->nextensions; i++) {
        uint16_t v = hello->extensions[i];

        if (NGX_SSL_FP_IS_GREASE_16(v)
            || v == NGX_SSL_FP_EXT_SERVER_NAME
            || v == NGX_SSL_FP_EXT_ALPN)
        {
            continue;
        }

        if (out->n == NGX_SSL_FP_MAX_ITEMS) {
            out->error = 1;
            return;
        }

        out->items[out->n++] = v;
    }

    ngx_ssl_fp_list_sort(out);
}


/* Collect the non GREASE cipher suites, in wire order. */
static void
ngx_ssl_fp_cipher_list(const ngx_ssl_fp_hello_t *hello, ngx_ssl_fp_list_t *out)
{
    size_t  i;

    out->n = 0;
    out->error = 0;

    for (i = 0; i < hello->nciphers; i++) {
        if (NGX_SSL_FP_IS_GREASE_16(ngx_ssl_fp_wi16(hello->ciphers, i))) {
            continue;
        }

        if (out->n == NGX_SSL_FP_MAX_ITEMS) {
            out->error = 1;
            return;
        }

        out->items[out->n++] = ngx_ssl_fp_wi16(hello->ciphers, i);
    }
}


/* Collect the non GREASE signature algorithms, in wire order. */
static void
ngx_ssl_fp_sigalg_list(const ngx_ssl_fp_hello_t *hello, ngx_ssl_fp_list_t *out)
{
    size_t  i;

    out->n = 0;
    out->error = 0;

    for (i = 0; i < hello->nsigalgs; i++) {
        if (NGX_SSL_FP_IS_GREASE_16(ngx_ssl_fp_wi16(hello->sigalgs, i))) {
            continue;
        }

        if (out->n == NGX_SSL_FP_MAX_ITEMS) {
            out->error = 1;
            return;
        }

        out->items[out->n++] = ngx_ssl_fp_wi16(hello->sigalgs, i);
    }
}


/* The ten character JA4 prefix, NUL terminated. */
static size_t
ngx_ssl_fp_ja4_prefix(const ngx_ssl_fp_hello_t *hello, char *out,
    size_t out_len)
{
    char        alpn[3];
    int         n;

    ngx_ssl_fp_ja4_alpn(hello, alpn);

    n = snprintf(out, out_len, "t%s%c%02u%02u%s",
                 ngx_ssl_fp_version_str(ngx_ssl_fp_ja4_version(hello)),
                 hello->has_sni ? 'd' : 'i',
                 (unsigned) ngx_ssl_fp_count_2(hello->ciphers,
                                               hello->nciphers),
                 (unsigned) ngx_ssl_fp_count_dec(hello->extensions,
                                               hello->nextensions),
                 alpn);

    if (n < 0 || (size_t) n + 1 > out_len) {
        return 0;
    }

    return (size_t) n;
}


size_t
ngx_ssl_fingerprint_ja4(const ngx_ssl_fp_hello_t *hello, char *out,
    size_t out_len)
{
    char              prefix[NGX_SSL_FP_JA4_PREFIX_SIZE + 1];
    char              ciphers[NGX_SSL_FP_MAX_ITEMS * 5 + 1];
    char              exts[NGX_SSL_FP_MAX_ITEMS * 5 + 1];
    char              sigalgs[NGX_SSL_FP_MAX_ITEMS * 5 + 1];
    char              epre[2 * NGX_SSL_FP_MAX_ITEMS * 5 + 3];
    char              chash[13];
    char              ehash[13];
    ngx_ssl_fp_list_t clist, elist, slist;
    unsigned char     digest[32];
    size_t            plen, clen, elen, slen, eplen;

    if (hello == NULL || out == NULL
        || out_len < NGX_SSL_FP_JA4_HASH_SIZE)
    {
        return 0;
    }

    if (ngx_ssl_fp_hello_oversized(hello)) {
        return 0;
    }

    plen = ngx_ssl_fp_ja4_prefix(hello, prefix, sizeof(prefix));
    if (plen == 0) {
        return 0;
    }

    ngx_ssl_fp_cipher_list(hello, &clist);
    ngx_ssl_fp_ja4_ext_list(hello, &elist);
    ngx_ssl_fp_sigalg_list(hello, &slist);

    if (clist.error || elist.error || slist.error) {
        return 0;
    }

    /* JA4 hashes the cipher list sorted, unlike JA4_r which keeps wire order */
    ngx_ssl_fp_list_sort(&clist);

    clen = ngx_ssl_fp_list_render(&clist, ciphers, sizeof(ciphers));
    elen = ngx_ssl_fp_list_render(&elist, exts, sizeof(exts));

    if ((clist.n != 0 && clen == 0) || (elist.n != 0 && elen == 0)) {
        return 0;
    }

    if (!ngx_ssl_fp_sha256(ciphers, clen, digest)) {
        return 0;
    }

    if (ngx_ssl_fp_hex(chash, sizeof(chash), digest, 6) != 12) {
        return 0;
    }

    /*
     * The extension pre-image is the sorted extension list optionally followed
     * by "_" and the signature algorithms in the order they were sent.  A
     * client that sent no extensions at all gets a fixed sentinel instead of
     * the hash of an empty string, so the field is visibly empty.
     */
    if (elist.n == 0) {
        memcpy(ehash, "000000000000", 13);

    } else {
        eplen = 0;
        memcpy(epre, exts, elen);
        eplen += elen;

        if (slist.n != 0) {
            slen = ngx_ssl_fp_list_render(&slist, sigalgs, sizeof(sigalgs));

            if (slen == 0) {
                return 0;
            }

            epre[eplen++] = '_';
            memcpy(epre + eplen, sigalgs, slen);
            eplen += slen;
        }

        epre[eplen] = '\0';

        if (!ngx_ssl_fp_sha256(epre, eplen, digest)) {
            return 0;
        }

        if (ngx_ssl_fp_hex(ehash, sizeof(ehash), digest, 6) != 12) {
            return 0;
        }
    }

    memcpy(out, prefix, plen);

    out[plen] = '_';
    memcpy(out + plen + 1, chash, 12);

    out[plen + 13] = '_';
    memcpy(out + plen + 14, ehash, 12);

    out[plen + 26] = '\0';

    return plen + 26;
}


size_t
ngx_ssl_fingerprint_ja4_raw(const ngx_ssl_fp_hello_t *hello, char *out,
    size_t out_len)
{
    char              prefix[NGX_SSL_FP_JA4_PREFIX_SIZE + 1];
    char              ciphers[NGX_SSL_FP_MAX_ITEMS * 5 + 1];
    char              exts[NGX_SSL_FP_MAX_ITEMS * 5 + 1];
    char              sigalgs[NGX_SSL_FP_MAX_ITEMS * 5 + 1];
    ngx_ssl_fp_list_t clist, elist, slist;
    size_t            plen, clen, elen, slen, n;

    if (hello == NULL || out == NULL || out_len == 0) {
        return 0;
    }

    if (ngx_ssl_fp_hello_oversized(hello)) {
        return 0;
    }

    plen = ngx_ssl_fp_ja4_prefix(hello, prefix, sizeof(prefix));
    if (plen == 0) {
        return 0;
    }

    ngx_ssl_fp_cipher_list(hello, &clist);
    ngx_ssl_fp_ja4_ext_list(hello, &elist);
    ngx_ssl_fp_sigalg_list(hello, &slist);

    if (clist.error || elist.error || slist.error) {
        return 0;
    }

    ngx_ssl_fp_list_sort(&clist);

    clen = ngx_ssl_fp_list_render(&clist, ciphers, sizeof(ciphers));
    elen = ngx_ssl_fp_list_render(&elist, exts, sizeof(exts));

    if ((clist.n != 0 && clen == 0) || (elist.n != 0 && elen == 0)) {
        return 0;
    }

    if (plen + 2 + clen + elen + 1 > out_len) {
        return 0;
    }

    memcpy(out, prefix, plen);
    n = plen;

    out[n++] = '_';
    memcpy(out + n, ciphers, clen);
    n += clen;

    out[n++] = '_';
    memcpy(out + n, exts, elen);
    n += elen;

    if (slist.n != 0) {
        slen = ngx_ssl_fp_list_render(&slist, sigalgs, sizeof(sigalgs));

        if (slen == 0 || n + 1 + slen + 1 > out_len) {
            return 0;
        }

        out[n++] = '_';
        memcpy(out + n, sigalgs, slen);
        n += slen;
    }

    out[n] = '\0';

    return n;
}


/* Read a big endian 16 bit field, advancing *p by two. */
#define NGX_SSL_FP_U16(buf, pos, out)                                       \
    do {                                                                     \
        if ((pos) + 2 > (len)) {                                             \
            return 0;                                                        \
        }                                                                    \
        (out) = ((uint16_t) (buf)[(pos)] << 8) | (uint16_t) (buf)[(pos) + 1];\
        (pos) += 2;                                                          \
    } while (0)


/* Read a big endian variable length vector header into |count| and |data|. */
#define NGX_SSL_FP_VECTOR(buf, pos, avail, count, data)                      \
    do {                                                                     \
        size_t _vlen;                                                        \
                                                                             \
        NGX_SSL_FP_U16((buf), (pos), _vlen);                                 \
                                                                             \
        if (_vlen > (avail) - (pos) || (_vlen & 1) != 0) {                   \
            return 0;                                                        \
        }                                                                    \
                                                                             \
        (count) = _vlen / 2;                                                 \
        (data) = (buf) + (pos);                                              \
        (pos) += _vlen;                                                      \
    } while (0)


int
ngx_ssl_fingerprint_parse_client_hello(const uint8_t *data, size_t len,
    ngx_ssl_fp_hello_t *hello, ngx_ssl_fp_scratch_t *scratch)
{
    size_t  pos = 0;
    size_t  end;
    size_t  count;

    if (data == NULL || hello == NULL || scratch == NULL) {
        return 0;
    }

    memset(hello, 0, sizeof(*hello));

    /* legacy_version, then the 32 byte random */
    NGX_SSL_FP_U16(data, pos, hello->version);

    if (pos + NGX_SSL_FP_RANDOM_SIZE > len) {
        return 0;
    }

    pos += NGX_SSL_FP_RANDOM_SIZE;

    /* session_id */
    if (pos + 1 > len) {
        return 0;
    }

    count = data[pos++];

    if (pos + count > len) {
        return 0;
    }

    pos += count;

    /* cipher_suites */
    NGX_SSL_FP_VECTOR(data, pos, len, count, hello->ciphers);
    hello->nciphers = count;

    if (count > NGX_SSL_FP_MAX_ITEMS) {
        return 0;
    }

    /* compression_methods */
    if (pos + 1 > len) {
        return 0;
    }

    count = data[pos++];

    if (pos + count > len) {
        return 0;
    }

    pos += count;

    /*
     * extensions.  The block length is the total number of bytes of
     * extension data, which is NOT necessarily even: each extension is
     * type(2) + length(2) + payload, and the payload may be any size.  So
     * the parity check that applies to the fixed width vectors above must
     * not be applied here.
     *
     * A ClientHello with no extension block ends here.
     */
    if (pos + 2 > len) {
        return 1;
    }

    count = (data[pos] << 8) | data[pos + 1];
    pos += 2;

    if (pos + count > len) {
        return 0;
    }

    end = pos + count;

    hello->extensions = scratch->ext_types;

    while (pos < end) {
        uint16_t  type;
        uint16_t  elen;
        size_t    epos;

        if (end - pos < 4) {
            return 0;
        }

        type = (data[pos] << 8) | data[pos + 1];
        pos += 2;

        elen = (data[pos] << 8) | data[pos + 1];
        pos += 2;

        if (pos + elen > end) {
            return 0;
        }

        epos = pos;

        if (hello->nextensions >= NGX_SSL_FP_MAX_ITEMS) {
            return 0;
        }

        scratch->ext_types[hello->nextensions++] = type;

        switch (type) {

        case 0x0000: /* server_name: presence is all JA4 needs */
            hello->has_sni = 1;
            break;

        case 0x000a: /* supported_groups */
            if (ngx_ssl_fp_wire_u16_vector(data + epos, elen,
                                           &hello->curves, &hello->ncurves))
            {
                return 0;
            }
            break;

        case 0x000b: /* ec_point_formats */
            hello->point_formats = data + epos;
            hello->npoint_formats = elen;
            break;

        case 0x000d: /* signature_algorithms */
            if (ngx_ssl_fp_wire_u16_vector(data + epos, elen,
                                           &hello->sigalgs, &hello->nsigalgs))
            {
                return 0;
            }
            break;

        case 0x0010: /* application_layer_protocol_negotiation */
            if (elen == 0) {
                break;
            }
            if (data[epos] >= elen) {
                break;
            }
            /* only the first protocol identifier is fingerprinted */
            hello->alpn = data + epos + 1;
            hello->alpn_len = data[epos];
            break;

        case 0x002b: /* supported_versions */
            if (ngx_ssl_fp_wire_u16_vector(data + epos, elen,
                                           &hello->supported_versions,
                                           &hello->nsupported_versions))
            {
                return 0;
            }
            break;

        default:
            break;
        }

        pos += elen;
    }

    return 1;
}