#!/bin/bash
#
# build-awslc.sh - CLI tool for building nginx-awslc Docker images
# Maintainer: Dmytro Burianov <dmytro@burianov.net>
#

set -e

# Default values
REGISTRY="${REGISTRY:-dburianov}"
IMAGE_NAME="${IMAGE_NAME:-nginx-awslc}"
NGINX_VERSION="${NGINX_VERSION:-release-1.31.4}"
AWS_LC_VERSION="${AWS_LC_VERSION:-v5.16.0}"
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
  -N, --nginx <version>          Nginx version (default: release-1.31.2)
  -A, --awslc <version>          AWS-LC version (default: v5.16.0)
  -t, --tag <suffix>             Tag suffix (default: YYYYMMDDHHMM)
  -p, --push                     Push to registry
  -f, --dockerfile <file>        Dockerfile path (default: Dockerfile.awslc)
  -q, --quiet                    Suppress output
  -v, --verbose                  Verbose output

Examples:
  $0 build                              # Build latest version
  $0 push --nginx release-1.29.5 \      # Build and push specific versions
       --awslc v1.67.0
  $0 local --registry myregistry        # Local build with custom registry
  $0 build -r dburianov -n test-image   # Custom image name

Version Combinations:
  Nginx 1.31.10 + AWS-LC v5.15.0
  Nginx 1.31.10 + AWS-LC v5.16.0 (default)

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
    echo -e "${GREEN}Available version combinations:${NC}"
    echo ""
    echo "  Nginx 1.29.5 + AWS-LC v1.67.0"
    echo "  Nginx 1.29.8 + AWS-LC v1.71.0"
    echo "  Nginx 1.31.0 + AWS-LC v1.73.0"
    echo "  Nginx 1.31.1 + AWS-LC v1.73.0"
    echo "  Nginx 1.31.2 + AWS-LC v1.73.0 (default)"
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
