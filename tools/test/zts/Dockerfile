# Stock ZTS PHP image with the parallel extension (real threads in one process), used to test the ZTS build of the distro.
# The extension is built from the pinned release tarball (the php:8.6 images do not ship pecl).
ARG PHP_IMAGE=php:8.5-zts
FROM ${PHP_IMAGE}
ARG PARALLEL_VERSION=1.2.16
RUN apt-get update && apt-get install -y --no-install-recommends $PHPIZE_DEPS && rm -rf /var/lib/apt/lists/* \
 && mkdir /tmp/parallel && cd /tmp/parallel \
 && curl -fsSL -o parallel.tgz "https://pecl.php.net/get/parallel-${PARALLEL_VERSION}.tgz" \
 && tar -xzf parallel.tgz --strip-components=1 \
 && phpize && ./configure --enable-parallel && make -j"$(nproc)" && make install \
 && docker-php-ext-enable parallel \
 && cd / && rm -rf /tmp/parallel \
 && php -m | grep -i parallel
