# TLS client fingerprinting (JA3 / JA4)

This document describes the JA3/JA4 implementation in
[`ngx_http_ssl_fingerprint/`](../ngx_http_ssl_fingerprint), the AWS-LC patch it
depends on, and — importantly — what does **not** work yet.

Read [Current limitations](#current-limitations) before relying on
`$ssl_ja3` or `$ssl_ja4`.

## Layout

| File | Role |
|---|---|
| `ngx_ssl_fingerprint.h` | Public API and the `ngx_ssl_fp_hello_t` description of a ClientHello |
| `ngx_ssl_fingerprint.c` | Parser and fingerprint routines. **No nginx dependency** |
| `test_fingerprint.c` | Unit tests, including the reference JA3 vectors and a pinned JA4 fixture |
| `ngx_http_ssl_fingerprint_module.c` | nginx glue: the `ssl_fingerprint` directive and the two variables |
| `config` | nginx add-on build description |

The split is deliberate. `ngx_ssl_fingerprint.c` consumes a plain description
of a ClientHello and produces fingerprints; it never touches a request, a
connection, or nginx's pools. That keeps the spec-sensitive arithmetic
isolated, makes it unit-testable without building nginx, and means the same
code works under OpenSSL, BoringSSL, QuicTLS and AWS-LC — only MD5 and SHA-256
are taken from libcrypto, and both the legacy one-shot and EVP entry points
exist everywhere.

## The two formats

### JA3

The MD5 of

```
<version>,<ciphers>,<extensions>,<curves>,<point_formats>
```

Fields are separated by `,`, values within a field by `-`, and every value is
decimal. GREASE values are dropped. A list absent from the ClientHello
contributes an empty field, which is why the pre-image may end in one or more
commas.

`ngx_ssl_fingerprint_ja3_raw()` returns that pre-image directly, which is far
more useful when comparing two clients than the hash alone.

### JA4

```
<proto><version><sni><nciphers><nextensions><alpn>
  _<sha256(sorted ciphers)[0:12]>
  _<sha256(sorted extensions + signature algorithms)[0:12]>
```

For example `t13d0205h2_f54dd463d39b_675b29d69375`.

`ngx_ssl_fingerprint_ja4_raw()` produces JA4_r, the same prefix with the sorted
lists spelled out instead of hashed.

## Public API

```c
#include "ngx_ssl_fingerprint.h"
```

Everything operates on `ngx_ssl_fp_hello_t`, a description of the ClientHello
whose lists point *into* the original buffer rather than at copies — so the
buffer must outlive the struct.

| Function | Purpose | Min. output buffer |
|---|---|---|
| `ngx_ssl_fingerprint_parse_client_hello()` | Fill a `ngx_ssl_fp_hello_t` from raw ClientHello bytes | caller supplies `ngx_ssl_fp_scratch_t` |
| `ngx_ssl_fingerprint_ja3()` | JA3 hash (32 hex chars + NUL) | `NGX_SSL_FP_JA3_HASH_SIZE` (33) |
| `ngx_ssl_fingerprint_ja3_raw()` | JA3 pre-image | `NGX_SSL_FP_JA3_RAW_SIZE` |
| `ngx_ssl_fingerprint_ja4()` | JA4 fingerprint | `NGX_SSL_FP_JA4_HASH_SIZE` |
| `ngx_ssl_fingerprint_ja4_raw()` | JA4_r | `NGX_SSL_FP_JA4_RAW_SIZE` |

All four fingerprint functions return the number of bytes written, or `0` on
error (NULL arguments, or a list longer than `NGX_SSL_FP_MAX_ITEMS`). The
parser returns `1` on success and `0` if the message is truncated, malformed,
or exceeds `NGX_SSL_FP_MAX_ITEMS` (128).

**Treat a `0` return as "unparseable", not "empty fingerprint".** The library
never silently fingerprints a truncated view of a ClientHello; a caller that
logs the result of a failed call would be recording a lie.

`parse_client_hello()` expects the handshake *body* — the bytes starting at
the two-byte `legacy_version` field, **excluding** the four-byte handshake
header. Both accessors discussed below provide exactly that.

## Getting the ClientHello out of AWS-LC

JA3/JA4 are computed from what the client *offered*. AWS-LC's stock API exposes
only what was *negotiated*, which is not the same thing and produces entirely
different fingerprints.

Two routes give the raw bytes:

1. `SSL_client_hello_get_raw()` — an AWS-LC accessor. This is the one the
   Dockerfile's patch adds.
2. An SSL message callback registered for `content_type == 22` and
   `msg_type == SSL_MT_CLIENT_HELLO`, whose `buf` argument is already the
   handshake body.

Route 2 is the more portable of the two and is what the earlier
`ngx_ssl_set_client_hello_callback` work was exploring; it does not require
patching the crypto library at all. Route 1 is simpler where available.

## The AWS-LC patch

`patches/aws-lc-client-hello-components.patch` exports the ClientHello
component accessors. It is applied in `Dockerfile.awslc` before AWS-LC is
configured:

```dockerfile
git apply --verbose /usr/src/patches/aws-lc-client-hello-components.patch \
    || patch -p1 < /usr/src/patches/aws-lc-client-hello-components.patch
cmake -GNinja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_INSTALL_PREFIX=/usr/local/ssl \
    -DBUILD_TESTING=OFF \
    -DDISABLE_GO=ON \
    ..
ninja && ninja install
```

The patch relies on AWS-LC's `ssl/libssl.txt` symbol registry, which only
exists from **v5.x** onwards. It will not apply to the v1.x releases — hence
the hard requirement on AWS-LC v5.x documented in the README.

Note that `cmake3` was previously used here. That binary does not exist on
Ubuntu 24.04 (the `cmake` package installs `cmake`), so the build could never
have succeeded. It was fixed to `cmake`; see [docs/REVIEW.md](REVIEW.md).

## Testing

The suite is nginx-independent and runs against a bare libcrypto:

```bash
cd ngx_http_ssl_fingerprint
cc -I. -o /tmp/test_fingerprint test_fingerprint.c ngx_ssl_fingerprint.c -lcrypto
/tmp/test_fingerprint
```

Expect **28 checks, 0 failures**. It also builds clean under
`-Wall -Wextra -Werror` and under `-fsanitize=address,undefined`; `.github/
workflows/tests.yml` runs all three on every push.

The tests pin the reference JA3 vectors published with
[salesforce/ja3](https://github.com/salesforce/ja3) and one JA4 fixture
(`t13d0205h2_f54dd463d39b_675b29d69375`). If a change makes the JA4 fixture
drift, that is a regression in the fingerprint, not a stale expectation —
re-derive it against the JA4 specification before touching the test.

## Current limitations

**The nginx module is not wired to this library.** This is the single most
important thing to know about this directory.

Specifically:

1. **`ngx_ssl_fingerprint.c` is never compiled into nginx.** The
   [`config`](../ngx_http_ssl_fingerprint/config) file lists only
   `ngx_http_ssl_fingerprint_module.c` in `NGX_ADDON_SRCS`. The library is
   present in the source tree and in the Docker build context, but it does not
   reach the binary.

2. **The module does not call the library at all.**
   `ngx_http_ssl_fingerprint_module.c` has no `#include "ngx_ssl_fingerprint.h"`.
   It computes its own values inline.

3. **`$ssl_ja3` is not JA3.** It MD5s a three-field string built from
   `SSL_version()` and `SSL_CIPHER_get_id(SSL_get_current_cipher())` — that is,
   the *negotiated* cipher, not the offered cipher list. There are no
   extensions, curves or point formats in it. The result will not match any
   JA3 value published elsewhere.

4. **`$ssl_ja4` is not JA4.** It is assembled by hand from a hardcoded
   `"0103"` field and a SHA-256 over a stringified cipher id. It matches no
   reference implementation and has never been validated against a fixture.

5. **The ClientHello is never captured.** Nothing registers a message callback
   and nothing calls the patched accessors, so the offered values are simply
   not available at the point where the variables are evaluated.

6. **`ssl_fingerprint on;` does nothing.** The directive is parsed and merged
   into `ngx_http_ssl_fp_conf_t.enable`, but neither variable getter reads that
   field. The flag is currently decorative.

The module is therefore safe to leave compiled in — it only computes values
when the variables are referenced — but **do not use `$ssl_ja3` or `$ssl_ja4`
for bot detection, allowlisting or any other security decision** until the
items below are done.

### What wiring it up requires

1. Add `ngx_ssl_fingerprint.c` to `NGX_ADDON_SRCS` in `config` (keeping the
   `ngx_module_srcs` branch in sync for the `--with-compat` dynamic-build case).
2. Capture the ClientHello bytes on the connection — via
   `SSL_client_hello_get_raw()` or a message callback — and stash them on
   `ngx_connection_t` so they outlive the handshake.
3. Rewrite the two variable getters to parse the captured bytes with
   `ngx_ssl_fingerprint_parse_client_hello()` and call
   `ngx_ssl_fingerprint_ja3()` / `ngx_ssl_fingerprint_ja4()`.
4. Make the getters actually consult `enable`, and decide what they should
   return when fingerprinting is off (unset, rather than a partial value).
5. Handle the `not_found` case on plaintext connections, which the current
   getters already do correctly.
6. Add an end-to-end test that fingerprints a real handshake and compares it
   against a known client, since the unit tests cannot cover the capture path.

Until then, the library is the source of truth and the module is scaffolding.
