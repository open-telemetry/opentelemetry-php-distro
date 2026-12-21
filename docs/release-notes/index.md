## Unreleased

### What's changed

- feat: support thread-safe (ZTS) PHP, for example Apache with the `event` or `worker` MPM. Every package contains libraries for both non-thread-safe and thread-safe PHP. See [Thread-safe (ZTS) PHP](https://github.com/open-telemetry/opentelemetry-php-distro/blob/main/docs/reference/supported-technologies.md#thread-safe-zts-php). (#189)
- feat: add the `OTEL_PHP_COORDINATOR_QUEUE_SEND_TIMEOUT` option (default `0`, no waiting). (#189)
- feat: the queue to the coordinator process holds 1000 messages instead of 100, for both non-thread-safe and thread-safe PHP. It uses about 4 MB of shared memory, allocated once per server (not per worker), and loses less telemetry under heavy load. (#189)
- fix: telemetry that does not fit in the full queue to the coordinator is no longer dropped silently, a `Dropping payload` warning with the number of dropped payloads is logged, at most once per second. (#189)
- fix: the default of `OTEL_PHP_MAX_SEND_QUEUE_SIZE` is `2MB` as documented (it was about 17% higher). (#189)
- fix: the `phpinfo()` section of the diagnostic file has the format of the SAPI (HTML for web servers, text for the CLI). (#189)

## 0.9.2

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.13.0](https://packagist.org/packages/open-telemetry/api#1.13.0)
- [open-telemetry/sdk 1.17.0](https://packagist.org/packages/open-telemetry/sdk#1.17.0)
- [open-telemetry/context 1.7.0](https://packagist.org/packages/open-telemetry/context#1.7.0)

### What's changed

- fix: bump guzzlehttp/guzzle to 7.19.1 (and guzzlehttp/psr7 to 2.13.8) to fix a security vulnerability (GHSA-jxpx-53gf-mvvw). No other PHP dependencies were changed.

## 0.9.1

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.13.0](https://packagist.org/packages/open-telemetry/api#1.13.0)
- [open-telemetry/sdk 1.17.0](https://packagist.org/packages/open-telemetry/sdk#1.17.0)
- [open-telemetry/context 1.7.0](https://packagist.org/packages/open-telemetry/context#1.7.0)

### What's changed

- fix: bump guzzlehttp/guzzle to 7.18.0 to fix security vulnerabilities (GHSA-q8xj-qg45-4pvq, GHSA-fhrc-5gm6-wm85). Other PHP dependencies were updated to their latest compatible versions.

## 0.9.0

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.12.0](https://packagist.org/packages/open-telemetry/api#1.12.0)
- [open-telemetry/sdk 1.17.0](https://packagist.org/packages/open-telemetry/sdk#1.17.0)
- [open-telemetry/context 1.6.0](https://packagist.org/packages/open-telemetry/context#1.6.0)

### Breaking changes

- **Post hooks run in reverse order of registration** (LIFO), as in opentelemetry-php-instrumentation, so hooks wrapping the same function nest properly. When several post hooks replace the return value, the first registered one now wins. The `#[WithSpan]` post runs before the post hooks of the function. (#177)

### What's changed

- feat: support PHP 8.6. Supported PHP versions are now 8.2 to 8.6.
- feat: hooks of internal functions use the Zend observer API instead of patching the function handler. Hooks of frameless functions (PHP 8.4+, for example `in_array()` or `str_contains()`) now run, a hook added after the function was called in the same request works from the next call, and a fatal error in a post hook no longer runs it again at shutdown. (#180)
- fix: the distro does not change the observer handlers of other extensions when it is disabled. (#180)
- fix: with inferred spans enabled, a fatal error or the execution time limit inside an internal function is no longer swallowed, the script ends as it would without the distro. (#180)
- fix: `exit()` called from a post hook or from the `#[WithSpan]` post handler terminates the script instead of being dropped silently. The remaining post hooks still run first, so what their pre hooks started is ended. (#177)
- fix: an `exit(code)` that is dropped inside a pre hook or while evaluating `#[WithSpan]`/`#[SpanAttribute]` arguments no longer changes the exit status of the process. (#177)
- fix: the first exception thrown by the `#[WithSpan]` handlers of a function is logged instead of being dropped silently, and `#[SpanAttribute]` on a private property of a parent class is read when the method runs on an instance of a subclass. (#177)
- fix: a pre hook that returns more arguments than the caller passed no longer crashes PHP, skipped parameters get their default values (literal ones also for a function without a caller, such as a shutdown function; there a default that is a constant expression becomes null, which fails the type check of a typed parameter). The key of the returned array can be the name of a parameter, it adds the argument as its index does, a pre hook that returns no such key no longer adds an argument. (#177)
- fix: a pre hook that returns the arguments no longer breaks the reference of an argument that is passed by reference, and no longer crashes PHP for an internal function with such a parameter (for example `str_replace()` with `$count`): the value is assigned through the reference. (#177)
- fix: `hook('\\Some\\Class', '\\Some\\func')` is the same hook as `hook('Some\\Class', 'Some\\func')`. (#177)
- fix: the called class name passed to hooks of static methods is no longer over-freed, and hooks of internal methods called through a closure receive the bound object. (#177)
- fix: closures with different `#[WithSpan]` attributes, and a trait method used by classes with different attributes, no longer share metadata (span name, kind, attributes). `#[WithSpan]` also applies when the function is called through `$obj->method(...)`, `Closure::fromCallable()` or `function(...)`. (#177)
- fix: `#[WithSpan]` and `#[SpanAttribute]`: exceptions and `exit()` raised while evaluating attribute arguments no longer reach the application, attributes declared on interface methods are applied to the implementation, variadic, extra and by-reference arguments are supported, values of `#[SpanAttribute]` that are not valid attribute values (null, objects) are skipped, and an invalid `SpanAttribute` name drops the attribute instead of renaming it. (#177)
- chore: add a pull request template. (#184)

## 0.8.0

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.12.0](https://packagist.org/packages/open-telemetry/api#1.12.0)
- [open-telemetry/sdk 1.17.0](https://packagist.org/packages/open-telemetry/sdk#1.17.0)
- [open-telemetry/context 1.6.0](https://packagist.org/packages/open-telemetry/context#1.6.0)

### Breaking changes

- **PHP 8.1 is no longer supported.** Supported PHP versions are now 8.2 to 8.5. `open-telemetry/sdk` 1.17, `api` 1.12, `context` 1.6, `exporter-otlp` 1.6 and `sdk-configuration` 0.10 require PHP 8.2. Users on PHP 8.1 should stay on the 0.7.x release.
- **Declarative configuration (`OTEL_CONFIG_FILE`)** follows `sdk-configuration` 0.10:
  - the file must declare `file_format: "1.0"`; the `1.0-rc.*` and `0.x` formats are rejected (update files that use `1.0-rc.2`),
  - `OTEL_CONFIG_FILE` names exactly one file,
  - the schema changes of configuration 1.0 apply, for example `disabled` became `enabled` in the tracer, meter and logger configurators, OTLP TLS settings moved under `tls`, `lowmemory` became `low_memory`, the `zipkin` exporter was removed, and an omitted `tracer_provider`, `meter_provider` or `logger_provider` is now a noop provider.
  - See the `sdk-configuration` 0.10.0 release notes for the full list.
- **HTTP export retries** in the SDK transport now only cover 429, 502, 503 and 504 (it used to retry 408, 429 and every 5xx). The distro's native OTLP transport keeps its own retry policy.
- `open-telemetry/exporter-otlp` 1.5.0 requires `gen-otlp-protobuf` 1.11.1 (OTLP proto v1.11.1, up from v1.8.0) and `google/protobuf` 4.31. If `ext-protobuf` is installed it must be 4.31 or newer.
- Code that extends or replaces the OTLP exporters must follow `exporter-otlp` 1.5.0: `ProtobufSerializer` no longer defines the `SUPPORTED_CONTENT_TYPES` type alias (use `ContentTypes::*`), and `MetricExporter` accepts an `AggregationTemporalitySelectorInterface` as its temporality argument.
- **Component registration in `open-telemetry/sdk` 1.17:** exporter and transport factories and propagators are registered through SPI (`RegistrarInterface`) the first time the `Registry` is asked for one, no longer by `_register.php` files that Composer includes. A component registered with `Registry::register*()` before that first lookup wins over the built-in one, one registered with `$clobber` always wins, and a package that registers a built-in name from its own autoload file now wins over the SDK's. Allow the `tbachert/spi` Composer plugin in `config.allow-plugins` of your application for this to take effect; without it the components are registered when their autoload files load, as before. The distro's own bundled dependencies are built with the plugin.
- **`Configuration::getEnum()` returns lowercase values** since `open-telemetry/sdk` 1.17. Code that compares its result with uppercase or mixed-case strings must use lowercase. Enum configuration values and component names are interpreted case-insensitively.

### What's changed

- chore: update open-telemetry packages (SDK 1.17.0, API 1.12.0, exporter-otlp 1.6.0, sdk-configuration 0.10.0, sem-conv 1.45.0 and the auto-instrumentation packages) (PR [#172](https://github.com/open-telemetry/opentelemetry-php-distro/pull/172))
- feat: the root span (transaction span) is created by the SDK's `AutoRootSpan` (URL grouping, request and response header capture and request body capture come from the SDK, see the upstream highlights). The distro still enables it by default for web and CLI, and the defaults are supplied to the distro's own SDK only, so an application's own copy of the SDK is not affected (PR [#172](https://github.com/open-telemetry/opentelemetry-php-distro/pull/172))
- fix: the distro's OTLP exporters (`Contrib/Otlp`) are compatible with `exporter-otlp` 1.5.0; without this the OTLP metric exporter could not be created (PR [#172](https://github.com/open-telemetry/opentelemetry-php-distro/pull/172))
- feat: native OTLP exporters aligned with `exporter-otlp` 1.6.0 (histogram `min`/`max` are not exported when they were not recorded), native semantic conventions 1.45.0 and OTLP proto v1.11.1 (PR [#172](https://github.com/open-telemetry/opentelemetry-php-distro/pull/172))
- fix(inferred-spans): keep instrumentation spans and their parents exported (PR [#167](https://github.com/open-telemetry/opentelemetry-php-distro/pull/167))
- fix(inferred-spans): end inferred spans natively before the post hooks of instrumentations run (PR [#170](https://github.com/open-telemetry/opentelemetry-php-distro/pull/170))
- feat: build the distro as a container image, for `COPY --from` (PR [#165](https://github.com/open-telemetry/opentelemetry-php-distro/pull/165))
- feat: publish the distro container image to ghcr.io on release (PR [#171](https://github.com/open-telemetry/opentelemetry-php-distro/pull/171))

### Upstream package highlights

- **opentelemetry-sdk 1.17.0** ([sdk 1.15.0→1.17.0](https://github.com/opentelemetry-php/sdk/compare/1.15.0...1.17.0)):
  - feat (1.17): components (exporter and transport factories, propagators) are registered through SPI (`RegistrarInterface`, needs the `tbachert/spi` Composer plugin), so the root span finds the OTLP exporter regardless of the order Composer loads the packages; `AutoRootSpan::start($notifySpanEnded)` keeps the callback when the root span was already started
  - breaking (1.17): `Configuration::getEnum()` returns lowercase values; enum configuration values and component names are interpreted case-insensitively
  - fix (1.17): consistent probability samplers compute the rejection threshold exactly; synchronous Gauge is stable
  - fix (1.16.1): the host resource detector no longer runs `ioreg`, `kenv` and `powershell.exe` through a shell (they are called by absolute path, without a shell)
  - feat: `AutoRootSpan::start()`, a root span that names spans `METHOD path` (grouped by `OTEL_PHP_TRANSACTION_URL_GROUPS`), captures the headers named in `OTEL_INSTRUMENTATION_HTTP_SERVER_CAPTURE_REQUEST_HEADERS` and `..._RESPONSE_HEADERS`, sets `http.response.status_code` and supports CLI scripts (`OTEL_PHP_TRANSACTION_SPAN_ENABLED`, `OTEL_PHP_TRANSACTION_SPAN_ENABLED_CLI`)
  - feat: opt-in request body capturing as `http.request.body.content` (`OTEL_PHP_INSTRUMENTATION_HTTP_SERVER_CAPTURE_REQUEST_BODY`, `..._MAX_SIZE`, 1024 bytes by default); only textual bodies are recorded and they are not redacted
  - feat: `OTEL_PHP_EXCLUDED_REQUEST_HEADERS` disables the SDK for web requests with a matching header
  - feat: composable samplers (experimental), `OTEL_METRICS_EXEMPLAR_FILTER` accepts `always_on`, `always_off` and `trace_based` (default), per-instrument-kind temporality selection, new view options (`DropAggregation`, attribute key filters)
  - fix: `OTEL_ATTRIBUTE_COUNT_LIMIT` and `OTEL_ATTRIBUTE_VALUE_LENGTH_LIMIT` were ignored; the wildcard matcher behind `OTEL_PHP_TRANSACTION_URL_GROUPS` matched texts it should not; every export failed when the HTTP client decoded a gzip response itself
  - an unparseable `OTEL_CONFIG_FILE` now logs a warning and leaves the SDK as noop instead of throwing
- **opentelemetry-api 1.12.0** ([api 1.10.0→1.12.0](https://github.com/opentelemetry-php/api/compare/1.10.0...1.12.0)), **opentelemetry-context 1.6.0** ([context 1.5.0→1.6.0](https://github.com/opentelemetry-php/context/compare/1.5.0...1.6.0)):
  - fix (1.12): `WithSpanHandler` uses the span name of `#[WithSpan(span_name: ...)]`; an unrecognised `OTEL_LOG_LEVEL` logs a warning and falls back to `info`
  - feat: `Logging::setLogLevel()`, `Severity::fromName()`, `Context::withLogger()`, tracecontext and baggage propagator providers for declarative configuration
  - fix: baggage propagator no longer drops entries with percent-encoded values (1.10.1); `exception.escaped` is no longer set by `trace()` and `WithSpanHandler`
  - change: the `Context` default logger writes to the internal logger (filtered by `OTEL_LOG_LEVEL`) instead of being a `NullLogger`
  - context: `EnvironmentGetterSetter` normalizes keys to environment variable names
- **opentelemetry-exporter-otlp 1.6.0** ([exporter-otlp 1.4.0→1.6.0](https://github.com/opentelemetry-php/exporter-otlp/compare/1.4.0...1.6.0)):
  - change (1.6): requires `open-telemetry/sdk` 1.17 and `tbachert/spi`; the exporter and transport factories are registered through SPI; passing a `Temporality` or a string as the temporality of `MetricExporter` is deprecated
  - fix (1.6): the `otlp/stdout` metrics exporter reads `OTEL_EXPORTER_OTLP_METRICS_TEMPORALITY_PREFERENCE`
  - feat: `OTEL_EXPORTER_OTLP_[SIGNAL_]CERTIFICATE`, `..._CLIENT_CERTIFICATE`, `..._CLIENT_KEY` and `..._INSECURE`
  - change: the `User-Agent` header is `OTel-OTLP-Exporter-PHP/<version>`; histogram data points without min and max are exported without them
  - fix: gRPC default endpoint and per-signal gRPC endpoints, `OTEL_EXPORTER_OTLP_METRICS_TEMPORALITY_PREFERENCE` is applied per instrument kind
- **sdk-configuration 0.10.0** ([config-sdk 0.9.0→0.10.0](https://github.com/opentelemetry-php/config-sdk/compare/0.9.0...0.10.0)):
  - feat: configuration file format 1.0, composable samplers, `log_level`, `compression: none`, view aggregations and attribute key patterns
  - fix: view `selector.unit`, `stream.aggregation` and `attribute_keys.excluded` were ignored; the OTLP client key was read from `client_certificate_file`
  - see the breaking changes above
- **sem-conv 1.45.0** ([sem-conv 1.38.0→1.45.0](https://github.com/opentelemetry-php/sem-conv/compare/1.38.0...1.45.0)): generated from semantic conventions 1.45.0
- **opentelemetry-auto-laravel 1.9.1** ([laravel 1.9.0→1.9.1](https://github.com/opentelemetry-php/contrib-auto-laravel/compare/1.9.0...1.9.1)):
  - fix: `db.query.text` is not set on the `getModels` span (it made `toSql()` throw for MongoDB); the query string is no longer mixed into `url.path`
  - `opentelemetry-auto-laravel` 1.10.0 is not included yet: it moves to the class-based `Instrumentation` API (the `LaravelInstrumentation::NAME` constant is gone, the instrumentation is configured through `LaravelConfiguration`), which needs a separate change in the distro
- **opentelemetry-auto-mysqli 0.5.0**, **opentelemetry-auto-pdo 0.6.0** (package changelogs: [mysqli 0.4.0→0.5.0](https://github.com/opentelemetry-php/contrib-auto-mysqli/compare/0.4.0...0.5.0), [pdo 0.5.0→0.6.0](https://github.com/opentelemetry-php/contrib-auto-pdo/compare/0.5.0...0.6.0)):
  - feat: SQLcommenter 0.3 support, deprecated `TraceAttributes` replaced by the namespaced SemConv classes
  - fix: binary SQL literals are preserved when SQLcommenter is installed
- **opentelemetry-auto-postgresql 0.4.1**, **opentelemetry-auto-slim 1.5.1** (package changelogs: [postgresql 0.4.0→0.4.1](https://github.com/opentelemetry-php/contrib-auto-postgresql/compare/0.4.0...0.4.1), [slim 1.5.0→1.5.1](https://github.com/opentelemetry-php/contrib-auto-slim/compare/1.5.0...1.5.1)):
  - deprecated `TraceAttributes` replaced by the namespaced SemConv classes
- **opentelemetry-metrics-runtime 0.3.0** ([metrics-runtime 0.2.0→0.3.0](https://github.com/opentelemetry-php/contrib-metrics-runtime/compare/0.2.0...0.3.0)):
  - feat: `process.paging.faults` and `process.uptime` runtime metrics

## 0.7.2

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.10.1](https://packagist.org/packages/open-telemetry/api#1.10.1)
- [open-telemetry/sdk 1.15.0](https://packagist.org/packages/open-telemetry/sdk#1.15.0)
- open-telemetry/context:
  - PHP 8.1: [1.5.0](https://packagist.org/packages/open-telemetry/context#1.5.0)
  - PHP 8.2: [1.6.0](https://packagist.org/packages/open-telemetry/context#1.6.0)
  - PHP 8.3: [1.6.0](https://packagist.org/packages/open-telemetry/context#1.6.0)
  - PHP 8.4: [1.6.0](https://packagist.org/packages/open-telemetry/context#1.6.0)
  - PHP 8.5: [1.6.0](https://packagist.org/packages/open-telemetry/context#1.6.0)

### What's changed

- Fix PHP 8.1 fatal from scoped polyfills (PR [#164](https://github.com/open-telemetry/opentelemetry-php-distro/pull/164))
- test(loader): cover the PHP detection table and version parsing (PR [#158](https://github.com/open-telemetry/opentelemetry-php-distro/pull/158))

## 0.7.1

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.10.1](https://packagist.org/packages/open-telemetry/api#1.10.1)
- [open-telemetry/sdk 1.15.0](https://packagist.org/packages/open-telemetry/sdk#1.15.0)
- [open-telemetry/context 1.6.0](https://packagist.org/packages/open-telemetry/context#1.6.0)

### What's changed

- fix: updated bundled PHP dependencies (including Symfony components) to versions that fix security advisories reported by `composer audit`
- build: pin the Composer release (PR [#160](https://github.com/open-telemetry/opentelemetry-php-distro/pull/160))
- fix(tests): install the unsigned rpm package with `--nosignature` in component tests (PR [#161](https://github.com/open-telemetry/opentelemetry-php-distro/pull/161))
- ci: use shared OSSF Scorecard workflow (PR [#148](https://github.com/open-telemetry/opentelemetry-php-distro/pull/148))

### Deprecation notice

The next release will drop support for PHP 8.1.

## 0.7.0

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.10.0](https://packagist.org/packages/open-telemetry/api#1.10.0)
- [open-telemetry/sdk 1.15.0](https://packagist.org/packages/open-telemetry/sdk#1.15.0)
- [open-telemetry/context 1.5.0](https://packagist.org/packages/open-telemetry/context#1.5.0)

### What's changed

- feat: update instrumentation packages and add header capture tests (PR [#155](https://github.com/open-telemetry/opentelemetry-php-distro/pull/155))
- feat: capture HTTP request/response headers as span attributes (PR [#151](https://github.com/open-telemetry/opentelemetry-php-distro/pull/151))
- ci: add shared security scanning workflow (PR [#145](https://github.com/open-telemetry/opentelemetry-php-distro/pull/145))
- chore: Increase renovate rules to reduce volume (PR [#147](https://github.com/open-telemetry/opentelemetry-php-distro/pull/147))
- chore: Docker images housekeeping (PR [#134](https://github.com/open-telemetry/opentelemetry-php-distro/pull/134))
- feat: add composer audit for PHP production dependencies (PR [#142](https://github.com/open-telemetry/opentelemetry-php-distro/pull/142))

### Upstream package highlights

- **opentelemetry-auto-laravel 1.9.0** (from 1.7.0):
  - fix: set `STATUS_ERROR` for non-zero exit codes in console `Command::execute`
  - fix: prevent span leak in Worker processes by ending spans on empty receive
  - fix: correct span kind to `KIND_SERVER` for Artisan `Kernel::handle`
  - fix: URL path construction in `httpTarget()` and queue name parameter index in `hookLater()`
  - feat: opt-in context flattening for improved faceted log search
- **opentelemetry-auto-curl 0.4.0** (from 0.2.0):
  - fix: deduplicate propagation headers on outgoing curl requests
  - feat: standardized header capture config option names (aligned with SDK-standard keys)
- **opentelemetry-auto-http-async 1.4.0** (from 1.2.0):
  - feat: standardized header capture config option names
- **opentelemetry-auto-psr18 1.4.0** (from 1.2.0):
  - feat: standardized header capture config option names; add PHP 8.5 support
- **opentelemetry-auto-postgresql 0.4.0** (stabilized from dev-main):
  - feat: SQLcommenter support for PostgreSQL (`pdo_pgsql`)
- **sdk-configuration 0.9.0** (from 0.8.0):
  - feat: OTel SDK self-observability metrics
  - feat: span suppression strategy now configurable via file-based config

## 0.6.1

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.10.0](https://packagist.org/packages/open-telemetry/api#1.10.0)
- [open-telemetry/sdk 1.15.0](https://packagist.org/packages/open-telemetry/sdk#1.15.0)
- [open-telemetry/context 1.5.0](https://packagist.org/packages/open-telemetry/context#1.5.0)

### What's changed

- fix: bump guzzlehttp/guzzle to fix security vulnerability (PR [#140](https://github.com/open-telemetry/opentelemetry-php-distro/pull/140))
- fix: reenabled Inferred Spans component test (PR [#132](https://github.com/open-telemetry/opentelemetry-php-distro/pull/132))
- docs: long-running PHP server support ([#137](https://github.com/open-telemetry/opentelemetry-php-distro/issues/137)) (PR [#138](https://github.com/open-telemetry/opentelemetry-php-distro/pull/138))

## 0.6.0

### This release is based on the following OpenTelemetry PHP packages:

- [open-telemetry/api 1.10.0](https://packagist.org/packages/open-telemetry/api#1.10.0)
- [open-telemetry/sdk 1.15.0](https://packagist.org/packages/open-telemetry/sdk#1.15.0)
- [open-telemetry/context 1.5.0](https://packagist.org/packages/open-telemetry/context#1.5.0)

### What's changed

- feat: add opentelemetry/opentelemetry-metrics-runtime to the distro ([#131](https://github.com/open-telemetry/opentelemetry-php-distro/issues/131))
- feat: bridge app-owned OpenTelemetry usage into the distro's scoped runtime ([#126](https://github.com/open-telemetry/opentelemetry-php-distro/issues/126))
- fix: hook() no longer requires the target class/function to already be declared ([#127](https://github.com/open-telemetry/opentelemetry-php-distro/issues/127))
- update open-telemetry/sdk package to 1.15.0 ([#133](https://github.com/open-telemetry/opentelemetry-php-distro/issues/133))
- feat: add Slim and Laravel auto-instrumentation component tests ([#128](https://github.com/open-telemetry/opentelemetry-php-distro/issues/128))
- feat: support local Composer package overrides for development ([#125](https://github.com/open-telemetry/opentelemetry-php-distro/issues/125))
- feat: improve changelog draft generator ([#135](https://github.com/open-telemetry/opentelemetry-php-distro/issues/135))

## 0.5.1

- fix: bump guzzlehttp/guzzle to fix security vulnerability (PR [#123](https://github.com/open-telemetry/opentelemetry-php-distro/pull/123))

## 0.5.0

- feat: add earlySetup to register OTLP transport before SDK initialization ([#121](https://github.com/open-telemetry/opentelemetry-php-distro/pull/121))
- feat: PSR18 auto instrumentation ([#111](https://github.com/open-telemetry/opentelemetry-php-distro/pull/111))
- feat: support file-based declarative configuration (OTEL_CONFIG_FILE) ([#106](https://github.com/open-telemetry/opentelemetry-php-distro/pull/106))
- Add #[WithSpan] / #[SpanAttribute] native attribute-based instrumentation ([#117](https://github.com/open-telemetry/opentelemetry-php-distro/issues/117)) ([#118](https://github.com/open-telemetry/opentelemetry-php-distro/pull/118))
- Support disabling scoped dependencies via configuration ([#95](https://github.com/open-telemetry/opentelemetry-php-distro/pull/95))
- fix: NOTICE file generation moved out of source ([#108](https://github.com/open-telemetry/opentelemetry-php-distro/pull/108))
- fix: prevent mock object leak in OpAmp tests ([#103](https://github.com/open-telemetry/opentelemetry-php-distro/pull/103))
- Fixed passing production options to component tests app code ([#107](https://github.com/open-telemetry/opentelemetry-php-distro/pull/107))
- Fixed ResourceAttributes deprecated ([#96](https://github.com/open-telemetry/opentelemetry-php-distro/pull/96))
- Fixed TraceAttributes deprecated ([#90](https://github.com/open-telemetry/opentelemetry-php-distro/pull/90))
- Fixed tests for debug_scoper_enabled=true ([#85](https://github.com/open-telemetry/opentelemetry-php-distro/pull/85))
- Run build cleanup and PHP tool scripts inside Docker ([#120](https://github.com/open-telemetry/opentelemetry-php-distro/pull/120))
- Improved unit tests to catch mismatches between options names, metadata and config snapshot ([#110](https://github.com/open-telemetry/opentelemetry-php-distro/pull/110))
- Refactored logging to use the same sink for tests and tools ([#102](https://github.com/open-telemetry/opentelemetry-php-distro/pull/102))
- Refactored simple component tests ([#101](https://github.com/open-telemetry/opentelemetry-php-distro/pull/101))
- Renamed ResourcesClient to ResourcesCleanerClient ([#100](https://github.com/open-telemetry/opentelemetry-php-distro/pull/100))
- Renamed appCodeArgs to appCodeRequestArgs ([#99](https://github.com/open-telemetry/opentelemetry-php-distro/pull/99))
- Added to BootstrapStageLoggingClassTrait a way to customize prod-log-… ([#98](https://github.com/open-telemetry/opentelemetry-php-distro/pull/98))
- Use get_config_option_by_name('enabled') instead of reading environment variable in PhpPartFacade ([#97](https://github.com/open-telemetry/opentelemetry-php-distro/pull/97))
- Adapted packages' PHP code layout to scoping ([#94](https://github.com/open-telemetry/opentelemetry-php-distro/pull/94))
- Renamed repo root directory for generated files from `build` to `_BUILT` ([#93](https://github.com/open-telemetry/opentelemetry-php-distro/pull/93))
- Add a fast development shortcut that only re-scopes distro code ([#92](https://github.com/open-telemetry/opentelemetry-php-distro/pull/92))
- Updated OpAmp configuration reference ([#89](https://github.com/open-telemetry/opentelemetry-php-distro/pull/89))
- PostgreSQL smoke component test ([#87](https://github.com/open-telemetry/opentelemetry-php-distro/issues/87)) ([#88](https://github.com/open-telemetry/opentelemetry-php-distro/pull/88))
- Removed retryDelayedHooks from InstrumentationBridge ([#86](https://github.com/open-telemetry/opentelemetry-php-distro/pull/86))
- OpAmp config improvements ([#84](https://github.com/open-telemetry/opentelemetry-php-distro/pull/84))
- Upgraded dev PHP dependencies ([#104](https://github.com/open-telemetry/opentelemetry-php-distro/pull/104))
- Update docker/setup-qemu-action action to v3.7.0 ([#112](https://github.com/open-telemetry/opentelemetry-php-distro/pull/112))
- Update docker/setup-buildx-action action to v3.12.0 ([#81](https://github.com/open-telemetry/opentelemetry-php-distro/pull/81))
- Update github/codeql-action action to v4.36.0 ([#113](https://github.com/open-telemetry/opentelemetry-php-distro/pull/113))

## 0.4.0

- Enabled support for PHP 8.5 ([#58](https://github.com/open-telemetry/opentelemetry-php-distro/issues/58)) (PR [#77](https://github.com/open-telemetry/opentelemetry-php-distro/pull/77))
- Added user bootstrap config option (PR [#76](https://github.com/open-telemetry/opentelemetry-php-distro/pull/76))
- Automate C++ semconv header generation during CMake configure ([#63](https://github.com/open-telemetry/opentelemetry-php-distro/issues/63)) (PR [#75](https://github.com/open-telemetry/opentelemetry-php-distro/pull/75))
- Update Laravel instrumentation to 1.7.0 (PR [#65](https://github.com/open-telemetry/opentelemetry-php-distro/pull/65))
- Update SDK and instrumentation modules (PR [#62](https://github.com/open-telemetry/opentelemetry-php-distro/pull/62))
- fix: selection of PHP version in component test docker image (PR [#61](https://github.com/open-telemetry/opentelemetry-php-distro/pull/61))

## 0.3.0

- fix: internal inferred spans filtering for scoped namespace (PR [#56](https://github.com/open-telemetry/opentelemetry-php-distro/pull/56))
- fix: use system_clock for Boost.Interprocess timed_receive to prevent futex spin loop causing high CPU ([#52](https://github.com/open-telemetry/opentelemetry-php-distro/issues/52)) (PR [#55](https://github.com/open-telemetry/opentelemetry-php-distro/pull/55))
- Enable vendor customizations and custom OpAMP consumers in PHP side ([#53](https://github.com/open-telemetry/opentelemetry-php-distro/issues/53)) ([#54](https://github.com/open-telemetry/opentelemetry-php-distro/issues/54)) (PR [#54](https://github.com/open-telemetry/opentelemetry-php-distro/pull/54

## 0.2.0

- Exposing artificial hook function if scoping is enabled (PR [#49](https://github.com/open-telemetry/opentelemetry-php-distro/pull/49))
- Dependency shadowing/scoping (PR [#47](https://github.com/open-telemetry/opentelemetry-php-distro/pull/47))

## 0.1.0

Initial technical preview release.

This is not an alpha or beta stability commitment.
The distro may not work correctly in all environments and may affect the behavior of the monitored application.
