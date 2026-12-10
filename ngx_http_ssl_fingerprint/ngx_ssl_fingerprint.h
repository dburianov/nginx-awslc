/*
 * ngx_ssl_fingerprint.h
 *
 * JA3 and JA4 TLS client fingerprint computation.
 *
 * The code in ngx_ssl_fingerprint.c is deliberately free of any nginx
 * dependency: it consumes a plain description of the ClientHello
 * (ngx_ssl_fp_hello_t) and produces the fingerprints.  That keeps the
 * spec-sensitive arithmetic isolated, easy to unit test, and usable from the
 * nginx module without dragging in request or connection state.
 *
 * OpenSSL is used for the MD5 and SHA-256 digests only.  Both the legacy
 * one-shot MD5()/SHA256() entry points and the EVP interface are available
 * across OpenSSL, BoringSSL, QuicTLS and AWS-LC, so no compatibility shim is
 * needed here.
 */

#ifndef _NGX_SSL_FINGERPRINT_H_
#define _NGX_SSL_FINGERPRINT_H_

#include <stddef.h>
#include <stdint.h>


/*
 * Upper bound on the number of items parsed out of a ClientHello.
 *
 * A ClientHello may in principle carry far more, but anything approaching this
 * limit is either a broken client or an attempt to blow up the caller's stack.
 * Callers that receive more items than this must treat the ClientHello as
 * unparseable rather than silently fingerprint a truncated view of it.
 */
#define NGX_SSL_FP_MAX_ITEMS  128

/* The client_random field of a ClientHello is always 32 bytes. */
#define NGX_SSL_FP_RANDOM_SIZE  32


/*
 * The ClientHello components that JA3 and JA4 are derived from.
 *
 * Every list is in the order it appeared on the wire unless stated otherwise.
 * GREASE values have NOT been filtered out yet; the fingerprint routines drop
 * them as they go, because JA3 and JA4 need different views of the same data.
 */
typedef struct {
    /* client_version ("legacy_version") field of the ClientHello */
    uint16_t              version;

    /*
     * Every list below is the raw big endian wire image taken straight from
     * the ClientHello, together with the number of elements it holds.  The
     * values are decoded on demand rather than copied, which keeps parsing
     * allocation free and avoids both the unaligned access and the byte
     * order hazard of aliasing the wire bytes as uint16_t.
     */

    /* cipher suites offered by the client */
    const uint8_t        *ciphers;
    size_t                nciphers;

    /*
     * Extension types, in wire order.  Unlike the other lists these cannot
     * be a wire pointer, because each extension is variable length, so the
     * types are decoded into caller supplied scratch space.
     */
    uint16_t             *extensions;
    size_t                nextensions;

    /* supported_groups (0x000a) contents */
    const uint8_t        *curves;
    size_t                ncurves;

    /* ec_point_formats (0x000b) contents, one byte per value */
    const uint8_t        *point_formats;
    size_t                npoint_formats;

    /* signature_algorithms (0x000d) contents, in wire order */
    const uint8_t        *sigalgs;
    size_t                nsigalgs;

    /* supported_versions (0x002b) contents */
    const uint8_t        *supported_versions;
    size_t                nsupported_versions;

    /* non-zero when the ServerName (0x0000) extension is present */
    int                   has_sni;

    /* the first value of the ALPN (0x0010) extension, or NULL when absent */
    const uint8_t        *alpn;
    size_t                alpn_len;
} ngx_ssl_fp_hello_t;


/* Decode element |i| of a big endian wire list of 16 bit values. */
#define ngx_ssl_fp_wi16(list, i)                                     \
    ((uint16_t) ((list)[(i) * 2] << 8 | (list)[(i) * 2 + 1]))


/*
 * ngx_ssl_fingerprint_ja3 computes the JA3 hash.
 *
 * JA3 is the MD5 of
 *
 *     <version>,<ciphers>,<extensions>,<curves>,<point_formats>
 *
 * where fields are separated by ",", values within a field are separated by
 * "-", and every value is decimal.  GREASE values are dropped from all four
 * lists.  A list that is absent from the ClientHello contributes an empty
 * field, which is why the string may end in one or more commas.
 *
 * |out| receives 32 lower case hex characters plus a terminating NUL and must
 * be at least 33 bytes long.  The function returns the length written, or 0 on
 * error (NULL arguments, or a list longer than NGX_SSL_FP_MAX_ITEMS).
 */
size_t ngx_ssl_fingerprint_ja3(const ngx_ssl_fp_hello_t *hello, char *out,
                               size_t out_len);


/*
 * ngx_ssl_fingerprint_ja3_raw computes the JA3 pre-image described above.
 *
 * This is the string that is hashed to produce JA3 and is exposed for
 * debugging and for comparing two clients field by field.  The caller supplies
 * the buffer; the function returns the length written or 0 on error.
 */
size_t ngx_ssl_fingerprint_ja3_raw(const ngx_ssl_fp_hello_t *hello, char *out,
                                   size_t out_len);


/*
 * ngx_ssl_fingerprint_ja4 computes the JA4 fingerprint.
 *
 * The result has the form
 *
 *     <proto><version><sni><nciphers><nextensions><alpn>
 *       _<sha256 of the sorted cipher list, first 12 hex chars>
 *       _<sha256 of the sorted extension list and signature algorithms,
 *          first 12 hex chars>
 *
 * for example "t13d1516h2_8daaf6152771_e5627efa2ab1".
 *
 * |out| must be at least 39 bytes for the hashed form.  The function returns
 * the length written or 0 on error.
 */
size_t ngx_ssl_fingerprint_ja4(const ngx_ssl_fp_hello_t *hello, char *out,
                               size_t out_len);


/*
 * ngx_ssl_fingerprint_ja4_raw computes JA4_r: the same prefix, but with the
 * sorted cipher list, the sorted extension list and the signature algorithms
 * spelled out instead of hashed.
 *
 * |out| must be sized for the number of items involved; the caller can use
 * NGX_SSL_FP_JA4_RAW_SIZE.  Returns the length written or 0 on error.
 */
size_t ngx_ssl_fingerprint_ja4_raw(const ngx_ssl_fp_hello_t *hello, char *out,
                                   size_t out_len);


/*
 * Buffer sizes for the outputs above.
 *
 * NGX_SSL_FP_JA3_RAW_SIZE covers five fields: a version of at most five
 * digits plus four lists of NGX_SSL_FP_MAX_ITEMS values of at most five
 * digits each, separated by "-" and terminated by NUL.
 *
 * NGX_SSL_FP_JA4_PREFIX_SIZE is the hashed prefix: protocol, version, SNI
 * flag, two counts and the ALPN pair.
 */
#define NGX_SSL_FP_JA3_HASH_SIZE   33
#define NGX_SSL_FP_JA3_RAW_SIZE                                        \
    (6 + 4 * (NGX_SSL_FP_MAX_ITEMS * 6 + 1))

#define NGX_SSL_FP_JA4_PREFIX_SIZE  10
#define NGX_SSL_FP_JA4_HASH_SIZE                                       \
    (NGX_SSL_FP_JA4_PREFIX_SIZE + 2 * (1 + 12) + 1)
#define NGX_SSL_FP_JA4_RAW_SIZE                                        \
    (NGX_SSL_FP_JA4_PREFIX_SIZE + 3                                    \
     + 3 * NGX_SSL_FP_MAX_ITEMS * 5 + 1)


/*
 * ngx_ssl_fingerprint_parse_client_hello fills |hello| from a ClientHello.
 *
 * |data| points at the ClientHello handshake body, that is the bytes starting
 * with the two byte legacy_version field and NOT including the four byte
 * handshake header (type plus three byte length).  Both the AWS-LC
 * SSL_client_hello_get_raw() accessor and the buf handed to an SSL msg
 * callback with content_type 22 and msg_type SSL_MT_CLIENT_HELLO provide
 * exactly this.
 *
 * On return every list points into |data| rather than at a copy, so |data|
 * must outlive |hello|.  Lists the ClientHello did not carry are left NULL
 * with a zero length.
 *
 * Returns 1 on success, or 0 if the message is truncated, malformed, or
 * carries more items than NGX_SSL_FP_MAX_ITEMS.
 */
/*
 * Scratch space the parser needs.  Extension types have to be decoded into a
 * real array because each extension is variable length, so the caller owns
 * this and passes it in.
 */
typedef struct {
    uint16_t  ext_types[NGX_SSL_FP_MAX_ITEMS];
} ngx_ssl_fp_scratch_t;


int ngx_ssl_fingerprint_parse_client_hello(const uint8_t *data, size_t len,
    ngx_ssl_fp_hello_t *hello, ngx_ssl_fp_scratch_t *scratch);


#endif /* _NGX_SSL_FINGERPRINT_H_ */