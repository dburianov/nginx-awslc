# Nginx with AWS-LC and JA3/JA4 Fingerprinting

High-performance Nginx build with AWS-LC SSL library, HTTP/3 support, and custom JA3/JA4 SSL fingerprinting module.

## Build
```bash
nginx version: nginx/1.29.3 (awslc)
built with OpenSSL 3.0.13 30 Jan 2024 (running with OpenSSL 3.4.0-dev )
TLS SNI support enabled
configure arguments: --prefix=/usr/local/nginx --modules-path=/usr/local/nginx/modules --lock-path=/tmp/nginx/nginx.lock --pid-path=/tmp/nginx/nginx.pid --conf-path=/usr/local/nginx/conf/nginx.conf --http-log-path=/dev/stdout --error-log-path=/dev/stderr --http-client-body-temp-path=/tmp/nginx/client-body-temp --http-proxy-temp-path=/tmp/nginx/proxy-temp --http-fastcgi-temp-path=/tmp/nginx/fastcgi-temp --http-uwsgi-temp-path=/tmp/nginx/uwsgi-temp --http-scgi-temp-path=/tmp/nginx/scgi-temp --with-http_xslt_module --with-http_ssl_module --with-http_mp4_module --with-http_flv_module --with-http_secure_link_module --with-http_dav_module --with-http_auth_request_module --with-compat --with-http_geoip_module --with-http_image_filter_module --with-google_perftools_module --with-debug --with-pcre-jit --without-pcre2 --with-ipv6 --with-http_stub_status_module --with-http_realip_module --with-http_addition_module --with-http_gzip_static_module --with-http_sub_module --with-stream --with-stream_geoip_module --with-stream_realip_module --with-stream_ssl_module --with-stream_ssl_preread_module --with-http_random_index_module --with-http_gunzip_module --with-http_v2_module --with-http_v3_module --with-http_slice_module --with-threads --with-file-aio --without-mail_pop3_module --without-mail_smtp_module --without-mail_imap_module --without-http_uwsgi_module --without-http_scgi_module --add-module=/usr/src/nginx_upstream_check_module --add-module=/usr/src/nginx-rtmp-module --add-module=/usr/src/ngx_devel_kit --add-module=/usr/src/lua-nginx-module --add-module=/usr/src/echo-nginx-module --add-module=/usr/src/nginx-ts-module --add-module=/usr/src/nginx-module-vts --add-module=/usr/src/nginx-module-stream-sts --add-module=/usr/src/nginx-module-sts --add-module=/usr/src/nginx-vod-module --add-module=/usr/src/njs/nginx --add-module=/usr/src/ModSecurity-nginx --add-module=/usr/src/headers-more-nginx-module --add-module=/usr/src/lua-upstream-nginx-module --add-module=/usr/src/status-nginx-module --add-module=/usr/src/ngx_brotli --add-module=/usr/src/set-misc-nginx-module --add-module=/usr/src/ngx_http_proxy_connect_module --add-module=/usr/src/ngx_cache_purge --add-module=/usr/src/ngx_http_substitutions_filter_module --add-module=/usr/src/nginx-http-auth-digest --add-module=/usr/src/ngx_http_geoip2_module --add-module=/usr/src/redis2-nginx-module --add-module=/usr/src/ngx_http_ssl_fingerprint --with-cc-opt='-I/usr/local/ssl/include -O3' --with-ld-opt='-L/usr/local/ssl/lib -L/usr/local/ssl/lib64' --build=awslc
```

## Features

- **Nginx 1.29.3** with AWS-LC (Amazon's cryptographic library)
- **HTTP/2 and HTTP/3 (QUIC)** support
- **JA3/JA4 SSL Fingerprinting** - Custom module for client identification
- **ModSecurity WAF** with OWASP Core Rule Set
- **Lua scripting** support (LuaJIT 2.1)
- **20+ Nginx modules** including Brotli, GeoIP2, VTS, RTMP
- **Multi-platform**: linux/amd64, linux/arm64

## SSL Fingerprinting

Custom `ngx_http_ssl_fingerprint` module provides:
- `$ssl_ja3` - JA3 fingerprint (MD5 hash)
- `$ssl_ja4` - JA4 fingerprint (format: `t13id0103h2_8daaf6152771_b17c474a414d`)

## Quick Start

```bash
docker run -d \
  --name nginx-awslc \
  -p 80:80 -p 443:443/tcp -p 443:443/udp \
  -v /path/to/nginx.conf:/usr/local/nginx/conf/nginx.conf \
  -v /path/to/ssl:/usr/local/nginx/conf/ssl:ro \
  dburianov/nginx-awslc:latest
```

## Configuration Example

```nginx
http {
    ssl_fingerprint on;
    
    log_format fingerprint '$remote_addr $ssl_ja3 $ssl_ja4 $request';
    access_log /var/log/nginx/access.log fingerprint;
    
    server {
        listen 443 ssl http2;
        listen 443 quic reuseport;
        
        ssl_certificate /usr/local/nginx/conf/ssl/cert.pem;
        ssl_certificate_key /usr/local/nginx/conf/ssl/key.pem;
        ssl_protocols TLSv1.2 TLSv1.3;
        
        add_header Alt-Svc 'h3=":443"; ma=86400';
        
        location / {
            add_header X-JA3 $ssl_ja3;
            add_header X-JA4 $ssl_ja4;
            proxy_pass http://backend;
        }
    }
}
```

## Included Modules

- ModSecurity-nginx (WAF)
- lua-nginx-module
- ngx_brotli (compression)
- nginx-module-vts (monitoring)
- headers-more-nginx-module
- ngx_http_geoip2_module
- nginx-rtmp-module (streaming)
- ngx_cache_purge
- redis2-nginx-module
- njs (JavaScript)
- And 10+ more

## SSL/TLS

- **AWS-LC** - Amazon's optimized cryptographic library
- TLS 1.2, TLS 1.3
- HTTP/3 over QUIC
- ALPN support (h2, h3)

## Use Cases

- Bot detection and mitigation
- Client fingerprinting for security
- High-performance web serving
- HTTP/3 early adoption
- ModSecurity WAF deployment
- Live streaming (RTMP/HLS)

## Tags

- `latest` - Latest stable build
- `YYYYMMDDHHMM` - Timestamped builds

## Source & Issues

GitHub: https://github.com/dburianov/nginx-awslc

## License

Nginx: BSD-2-Clause  
AWS-LC: Apache-2.0 / ISC
