ARG PHP_BASE_IMAGE
FROM ${PHP_BASE_IMAGE}

# pcntl is needed by the tests of exit() called by a signal handler. It is part of PHP, but the official images do not build
# it in. PHPIZE_DEPS (the tools docker-php-ext-install needs) is defined by the official PHP images, apt-get is for the
# Debian ones, apk for the Alpine ones. OPcache is built in since PHP 8.5, the tests that need it (JIT, refcounted class names)
# are skipped without it.
# zend_test provides a second, independent observer (zend_test.observer.*), the tests of the interference between the distro
# and other observers need it. It includes libxml headers, hence libxml2-dev.
RUN set -eu; \
    if command -v apt-get > /dev/null 2>&1; then \
        apt-get update -qq; \
        apt-get install -y -qq --no-install-recommends ${PHPIZE_DEPS} libxml2-dev; \
        rm -rf /var/lib/apt/lists/*; \
    else \
        apk add --no-cache ${PHPIZE_DEPS} libxml2-dev; \
    fi; \
    docker-php-ext-install pcntl; \
    php -m | grep -qx pcntl; \
    CPPFLAGS="$(pkg-config --cflags libxml-2.0) -I/usr/src/php" docker-php-ext-install zend_test; \
    php -m | grep -qx zend_test; \
    if [ "$(php -r 'echo PHP_VERSION_ID;')" -lt 80500 ]; then docker-php-ext-install opcache; fi
