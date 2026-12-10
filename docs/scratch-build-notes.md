
docker buildx create --use

ARCH="linux/amd64,linux/arm64/v8"

docker build --platform $ARCH -t nginx_ubuntu --progress plain -f Dockerfile.ubuntu .
docker build --platform $ARCH -t nginx_ubuntu_git --progress plain -f Dockerfile.git .
docker build --platform $ARCH -t nginx_ubuntu_pre_pack --load --progress plain -f Dockerfile.lua_modsecurity_geoip .

docker build --platform $ARCH -t nginx_quictls_lib --load --progress plain -f Dockerfile.quictls_lib .
docker build --platform $ARCH -t nginx_quictls_patches --load --progress plain -f Dockerfile.quictls_patches .
docker build --platform $ARCH -t nginx_quictls_build --load --progress plain -f Dockerfile.nginx.quictls .

docker build --platform $ARCH -t nginx_build_nginx-otel --load --progress plain -f Dockerfile.nginx.nginx_otel .
docker build --platform $ARCH -t nginx_build_otel-nginx --load --progress plain -f Dockerfile.nginx.otel_nginx .

docker build --platform $ARCH -t nginx_quictls_post --load --progress plain --build-arg SSL=quictls -f Dockerfile.nginx.post .
docker build --platform $ARCH -t nginx_quictls_cache:latest --load --progress plain --build-arg SSL=quictls -f Dockerfile.final .




docker build --platform $ARCH -t nginx_boringssl_lib --load --progress plain -f Dockerfile.boringssl_lib .
docker build --platform $ARCH -t nginx_boringssl_patches --load --progress plain -f Dockerfile.boringssl_patches .
docker build --platform $ARCH -t nginx_boringssl_build --load --progress plain -f Dockerfile.nginx.boringssl .
docker build --platform $ARCH -t nginx_boringssl_post --load --progress plain --build-arg SSL=boringssl -f Dockerfile.nginx.post .
docker build --platform $ARCH -t nginx_boringssl_cache:latest --load --progress plain --build-arg SSL=boringssl -f Dockerfile.final .


docker run -d --name ttt registry.burianov.net/burianov/nginx-aio:quictls-latest
sleep 10
docker container logs ttt
docker run --rm --entrypoint="" registry.burianov.net/burianov/nginx-aio:quictls-latest nginx -V
docker container stop ttt
docker container rm ttt

docker run -d --name ttt registry.burianov.net/burianov/nginx-aio:boringssl-latest
sleep 10
docker container logs ttt
docker run --rm --entrypoint="" registry.burianov.net/burianov/nginx-aio:boringssl-latest nginx -V
docker container stop ttt
docker container rm ttt

docker run --rm --entrypoint="" registry.burianov.net/burianov/nginx-aio:boringssl-latest ls -la /usr/local/nginx/modules /usr/local/nginx/sbin

