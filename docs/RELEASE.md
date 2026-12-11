# Cutting a release

## Registries

The image is published to two registries from the same build:

| Registry | Reference |
|---|---|
| Docker Hub | `dburianov/nginx-awslc` |
| GitHub Container Registry | `ghcr.io/dburianov/nginx-awslc` |

Both are driven by a single `docker/metadata-action` step in
`.github/workflows/build.yml`, so the tag sets cannot diverge.

## Tag scheme

| Tag | When | Notes |
|---|---|---|
| `latest` | default branch only | controlled by `enable={{is_default_branch}}` |
| `YYYYMMDDHHMM` | every build | UTC build timestamp, unique per run |
| `<nginx>-<awslc>` | every build | e.g. `release-1.31.11-v5.16.0` |
| `sha-<short>` | every build | the commit the image was built from |

The version-pair tag is the one to use when you need to pin: it tells you
exactly which nginx and which AWS-LC are inside. `latest` moves.

`latest` is deliberately not applied to non-default-branch builds, so a
feature-branch build can never shadow the released image.

## Releasing

Releases are produced by `.github/workflows/build.yml`. There is no separate
tag-and-release step; the timestamp and version tags are the release
identifiers.

To ship a new version:

1. Update `versions.env`:

   ```
   NGINX_VERSION=release-1.31.12
   AWS_LC_VERSION=v5.17.0
   ```

2. Confirm both refs actually exist upstream:

   ```bash
   git ls-remote --tags https://github.com/nginx/nginx \
       "refs/tags/${NGINX_VERSION}"
   git ls-remote --tags https://github.com/aws/aws-lc \
       "refs/tags/${AWS_LC_VERSION}"
   ```

3. Check the openresty patch set still has a directory for the nginx version.
   If not, leave `NGINX_PATCHES_VERSION` alone or move it to the newest
   available directory:

   ```bash
   curl -s "https://api.github.com/repos/openresty/openresty/contents/patches/nginx?ref=master" \
       | grep -o '"name": "[0-9.]*"' | sort -V | tail
   ```

4. Verify the local patches still apply. These are the steps most likely to
   fail: `patches/aws-lc-client-hello-components.patch` edits AWS-LC internals
   and a minor release can move them, and
   `patches/lua-nginx-module-awslc-early-export-guard.patch` edits
   lua-nginx-module master (the module tracks its default branch), so it breaks
   whenever upstream touches that guard:

   ```bash
   git clone --depth 1 -b "$AWS_LC_VERSION" https://github.com/aws/aws-lc.git /tmp/aws-lc
   cd /tmp/aws-lc && git apply --check \
       /path/to/repo/patches/aws-lc-client-hello-components.patch
   git clone --depth 1 https://github.com/openresty/lua-nginx-module.git /tmp/lua-nginx-module
   cd /tmp/lua-nginx-module && git apply --check \
       /path/to/repo/patches/lua-nginx-module-awslc-early-export-guard.patch
   ```

5. Run the local gates before pushing:

   ```bash
   cd ngx_http_ssl_fingerprint
   cc -I. -Wall -Wextra -Werror -o /tmp/tf test_fingerprint.c \
       ngx_ssl_fingerprint.c -lcrypto && /tmp/tf
   cd ..
   bash -n build-awslc.sh docker-entrypoint.sh
   yamllint -d relaxed .github/workflows
   ```

6. Commit. The push triggers `build.yml` via the `paths` filter, which covers
   `versions.env` and `Dockerfile.awslc`.

7. Watch the run. The "Build versions" section of the job summary records
   exactly which versions were used.

8. Smoke-test the published image:

   ```bash
   docker run --rm --entrypoint="" dburianov/nginx-awslc:latest nginx -V
   ```

   Check that the reported nginx version matches `versions.env`.

## Triggering a build by hand

Use **Run workflow** on the `build` workflow. Both version inputs are
optional; leaving one empty falls back to `versions.env`.

The inputs are passed to the build step as environment variables rather than
interpolated into the script, so they cannot be used for shell injection.

## If a release is broken

Re-run the workflow from the previous good commit, or build the known-good
version pair explicitly:

```bash
./build-awslc.sh push -N release-1.31.11 -A v5.16.0
```

The version-pair tag means the previously published image is always
identifiable. Do not delete `latest` without first republishing a known-good
build under it.

## Weekly rebuilds

The schedule (`0 3 * * 1`, Monday 03:00 UTC) exists to pick up base-image
security updates. Note the caveat in [REVIEW.md](REVIEW.md): because most
third-party modules are cloned at their default branch and the helper stages
are `:latest`, a scheduled rebuild can change the image contents even when
`versions.env` is untouched. Pinning those refs is tracked as an open item.
