## Build overwrite_bootloader
FROM archlinux:base-devel AS cpp-build

RUN pacman -Syu --noconfirm --needed clang lld llvm python curl

WORKDIR /build/overwrite_bootloader
COPY overwrite_bootloader/ .

ARG LIBRECALC_TAG=latest
RUN if [ "$LIBRECALC_TAG" = latest ]; then \
        base="https://github.com/NumCrack/LibreCalc/releases/latest/download"; \
    else \
        base="https://github.com/NumCrack/LibreCalc/releases/download/$LIBRECALC_TAG"; \
    fi \
    && curl -fsSL -o librecalc-bootloader.dfu "$base/librecalc-bootloader.dfu"

RUN make clean all EXPORT_DIR=build


## Build VitePress docs
FROM node:22-slim AS docs-build

RUN corepack enable && corepack prepare pnpm@latest --activate

WORKDIR /build/docs
COPY docs/package.json docs/pnpm-lock.yaml docs/pnpm-workspace.yaml ./
RUN pnpm install --frozen-lockfile

COPY docs/ .

COPY --from=cpp-build /build/overwrite_bootloader/build/slot_a.bin .vitepress/theme/assets/slot_a.bin
COPY --from=cpp-build /build/overwrite_bootloader/build/slot_b.bin .vitepress/theme/assets/slot_b.bin

RUN pnpm build


# Serve with nginx
FROM nginx:alpine AS runtime

COPY --from=docs-build /build/docs/.vitepress/dist /usr/share/nginx/html

COPY <<'NGINX' /etc/nginx/conf.d/default.conf
server {
    listen 80;
    server_name _;
    root /usr/share/nginx/html;
    index index.html;

    # Hashed assets: immutable cache
    location /assets/ {
        add_header Cache-Control "public, max-age=31536000, immutable";
        try_files $uri =404;
    }

    # HTML: always revalidate
    location ~* \.html$ {
        add_header Cache-Control "public, max-age=0, must-revalidate";
        try_files $uri =404;
    }

    location / {
        try_files $uri $uri.html $uri/index.html =404;
    }

    error_page 404 /404.html;
    location = /404.html {
        internal;
    }

    gzip on;
    gzip_types text/html text/css application/javascript application/json image/svg+xml;
}
NGINX

EXPOSE 80
