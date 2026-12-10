# Security Policy

This image bundles nginx, Amazon's AWS-LC cryptographic library, and a TLS
client-fingerprinting module. Vulnerabilities in any of those matter more than
usual, and the fingerprinting code in particular touches values that clients
control.

## Supported versions

There are **no tagged releases yet**. Support currently tracks whatever
`versions.env` pins on the default branch — at the time of writing,
nginx `release-1.31.11` with AWS-LC `v5.16.0`.

Because the image is rebuilt weekly, a given tag's contents can change even
when the version pair does not. If you need reproducibility, pin the
`<nginx>-<awslc>` tag and check `docker image inspect`.

## Reporting a vulnerability

Please **do not** open a public issue for security vulnerabilities.

- Preferred: GitHub → Security → *Report a vulnerability*
  (private vulnerability reporting) on
  `dburianov/nginx-awslc`.
- Alternative: email `dmytro@burianov.net`.

Include: affected component, the image tag and architecture, the output of
`nginx -V`, reproduction steps, and an impact assessment.

## Scope, highest priority first

1. **The AWS-LC ClientHello patch** (`patches/aws-lc-client-hello-components.patch`).
   It modifies the internals of a cryptographic library to expose values a
   client *offered*. A defect here is a crypto-library defect and gets the
   most scrutiny.
2. **The fingerprint module** (`ngx_http_ssl_fingerprint/`). It parses
   untrusted, client-supplied ClientHello data — malformed input, integer
   overflow, and out-of-bounds reads are all in scope.
3. **TLS and protocol configuration** — the `--with-*` build flags, protocol
   and cipher defaults, and the self-signed certificate generation in
   `docker-entrypoint.sh`.
4. **Build and supply chain** — anything that could cause a different binary
   to be built than the one described, e.g. unpinned sources.
5. **Runtime** — `docker-entrypoint.sh`, and the shipped `conf/` templates.

## Known limitation — please read first

`$ssl_ja3` and `$ssl_ja4` are **not currently wired** to the fingerprint
library. They are derived from the negotiated cipher rather than the captured
ClientHello, so they will not match published JA3/JA4 values.

**A fingerprint mismatch is therefore not a reportable vulnerability.** It is
a documented gap with a fix plan in
[docs/SSL-FINGERPRINT.md](https://github.com/dburianov/nginx-awslc/blob/main/docs/SSL-FINGERPRINT.md).
Please do not report it as one — open a regular issue or a PR instead if you
want to help close it.

## Response

This is a single-maintainer project: expect an acknowledgement within a few
days and a fix or mitigation plan within a couple of weeks for confirmed
issues.
