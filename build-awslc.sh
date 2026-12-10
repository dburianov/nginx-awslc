#!/bin/bash
#
# build-awslc.sh - CLI tool for building nginx-awslc Docker images
# Maintainer: Dmytro Burianov <dmytro@burianov.net>
#

set -e

# Default values
#
# NGINX_VERSION and AWS_LC_VERSION are read from versions.env so that this
# script, the Makefile and the CI workflow cannot drift apart.  Override with
# -N/-A or by exporting the variables.
read_version() {
    grep -E "^$1=" versions.env 2>/dev/null | head -n1 | cut -d= -f2- \
        | tr -d '[:space:]'
}

REGISTRY="${REGISTRY:-dburianov}"
IMAGE_NAME="${IMAGE_NAME:-nginx-awslc}"
NGINX_VERSION="${NGINX_VERSION:-$(read_version NGINX_VERSION)}"
AWS_LC_VERSION="${AWS_LC_VERSION:-$(read_version AWS_LC_VERSION)}"
TAG_SUFFIX="$(date +%Y%m%d%H%M)"
PUSH="false"
DOCKERFILE="Dockerfile.awslc"

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

# Usage information
usage() {
    cat << EOF
${GREEN}nginx-awslc Docker Build Tool${NC}

Usage: $0 [OPTIONS] COMMAND

Commands:
  build        Build the Docker image (default)
  push         Build and push to registry with multi-platform support
  local        Quick local build without multi-platform
  versions     Show available version combinations
  help         Show this help message

Options:
  -r, --registry <registry>      Docker registry (default: dburianov)
  -n, --name <image-name>        Image name (default: nginx-awslc)
  -N, --nginx <version>          Nginx version (default: from versions.env)
  -A, --awslc <version>          AWS-LC version (default: from versions.env)
  -t, --tag <suffix>             Tag suffix (default: YYYYMMDDHHMM)
  -p, --push                     Push to registry
  -f, --dockerfile <file>        Dockerfile path (default: Dockerfile.awslc)
  -q, --quiet                    Suppress output
  -v, --verbose                  Verbose output

Examples:
  $0 build                              # Build latest version
  $0 push --nginx release-1.31.9 \      # Build and push specific versions
       --awslc v5.15.0
  $0 local --registry myregistry        # Local build with custom registry
  $0 build -r dburianov -n test-image   # Custom image name

Versions:
  Read from versions.env at build time.  Override with -N and -A.

NOTE: AWS-LC v5.x is required.  The JA3/JA4 fingerprint module depends on
      patches/aws-lc-client-hello-components.patch, which exports the
      ClientHello components.  That patch does not apply to the older
      v1.x releases (they have no ssl/libssl.txt symbol registry).

EOF
}

# Log functions
log_info() {
    echo -e "${BLUE}[INFO]${NC} $1"
}

log_success() {
    echo -e "${GREEN}[SUCCESS]${NC} $1"
}

log_warning() {
    echo -e "${YELLOW}[WARNING]${NC} $1"
}

log_error() {
    echo -e "${RED}[ERROR]${NC} $1" >&2
}

# Build function
do_build() {
    local push_flag=""
    if [[ "$PUSH" == "true" ]]; then
        push_flag="--push"
    fi

    log_info "Building nginx-awslc Docker image..."
    log_info "  Registry:     ${REGISTRY}"
    log_info "  Image Name:   ${IMAGE_NAME}"
    log_info "  Nginx Ver:    ${NGINX_VERSION}"
    log_info "  AWS-LC Ver:   ${AWS_LC_VERSION}"
    log_info "  Tag Suffix:   ${TAG_SUFFIX}"
    log_info "  Push Enabled: ${PUSH}"

    echo ""
    
    docker buildx build \
        --platform linux/amd64,linux/arm64 \
        --tag "${REGISTRY}/${IMAGE_NAME}:latest" \
        --tag "${REGISTRY}/${IMAGE_NAME}:${TAG_SUFFIX}" \
        --tag "${REGISTRY}/${IMAGE_NAME}:${NGINX_VERSION}-${AWS_LC_VERSION}" \
        ${push_flag} \
        -f "${DOCKERFILE}" \
        .
}

# Local build function
do_local_build() {
    log_info "Building nginx-awslc for local use..."
    
    docker build \
        --tag "${IMAGE_NAME}_build" \
        --progress plain \
        --load \
        -f "${DOCKERFILE}" \
        .
}

# Show versions
show_versions() {
    echo -e "${GREEN}Pinned versions (versions.env):${NC}"
    echo ""
    grep -E '^[A-Z_]+=' versions.env 2>/dev/null | sed 's/^/  /' \
        || echo "  (versions.env not found - run from the repository root)"
    echo ""
    echo "NOTE: AWS-LC v5.x is required.  The JA3/JA4 fingerprint module depends on"
    echo "      patches/aws-lc-client-hello-components.patch, which exports the"
    echo "      ClientHello components.  That patch does not apply to the older"
    echo "      v1.x releases (they have no ssl/libssl.txt symbol registry)."
}

# Parse command line arguments
COMMAND="${1:-build}"
shift || true

while [[ $# -gt 0 ]]; do
    case $1 in
        -r|--registry)
            REGISTRY="$2"
            shift 2
            ;;
        -n|--name)
            IMAGE_NAME="$2"
            shift 2
            ;;
        -N|--nginx)
            NGINX_VERSION="$2"
            shift 2
            ;;
        -A|--awslc)
            AWS_LC_VERSION="$2"
            shift 2
            ;;
        -t|--tag)
            TAG_SUFFIX="$2"
            shift 2
            ;;
        -p|--push)
            PUSH="true"
            shift
            ;;
        -f|--dockerfile)
            DOCKERFILE="$2"
            shift 2
            ;;
        -q|--quiet)
            # Quiet mode not fully implemented yet
            shift
            ;;
        -v|--verbose)
            set -x
            shift
            ;;
        help|--help|-h)
            usage
            exit 0
            ;;
        versions|--versions|-V)
            show_versions
            exit 0
            ;;
        *)
            log_error "Unknown option: $1"
            usage
            exit 1
            ;;
    esac
done

if [[ -z "$NGINX_VERSION" || -z "$AWS_LC_VERSION" ]]; then
    log_error "Could not resolve NGINX_VERSION / AWS_LC_VERSION from versions.env."
    echo "Run from the repository root, or pass -N and -A explicitly." >&2
    exit 1
fi

# Execute command
case $COMMAND in
    build|b)
        do_build
        log_success "Build completed!"
        ;;
    push|p)
        PUSH="true"
        do_build
        log_success "Push completed!"
        ;;
    local|l)
        do_local_build
        log_success "Local build completed!"
        ;;
    versions|v)
        show_versions
        ;;
    help|h|--help)
        usage
        ;;
    *)
        log_error "Unknown command: $COMMAND"
        usage
        exit 1
        ;;
esac
