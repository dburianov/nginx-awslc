<!--
Thanks for contributing to nginx-awslc!
Keep PRs focused; one logical change per PR.
-->

## What does this PR do?

-

## Checklist

- [ ] Fingerprint tests pass in all three configs (plain, `-Wall -Wextra
      -Werror`, `-fsanitize=address,undefined`)
- [ ] `bash -n` clean on `build-awslc.sh` and `docker-entrypoint.sh`
- [ ] `yamllint -d relaxed .github/` clean if any YAML changed
- [ ] Version bumps made in `versions.env` **only** — no version hardcoded in
      a Dockerfile, Makefile or script
- [ ] `NGINX_PATCHES_VERSION` left alone unless the openresty patch tree
      actually moved (see `docs/BUILDING.md`)
- [ ] Action refs pinned to full SHAs with version comments if a workflow
      changed
- [ ] `linux/amd64,linux/arm64` still configured if `Dockerfile.awslc` or the
      build scripts changed
- [ ] Docs updated if behaviour changed

## Related issues

Closes #
