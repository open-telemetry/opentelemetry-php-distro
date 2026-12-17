# Limitations

This page describes known limitations and constraints of OpenTelemetry PHP Distro.

## Running with another PHP telemetry agent

Do not run OpenTelemetry PHP Distro together with another PHP APM or OpenTelemetry agent in the same process. Running both can cause conflicts, duplicate instrumentation, and unstable behavior.

## `open_basedir`

If `open_basedir` is enabled in `php.ini`, the distro installation path must be included in allowed paths, otherwise the agent may fail to load.

## Thread-safe (ZTS) PHP

With a thread-safe PHP (for example Apache with the `event` or `worker` MPM, or CLI scripts that use `parallel`):

- All threads of all processes send their telemetry to one coordinator process through a queue with a limited size. When the queue is full, the data that does not fit is dropped, which is reported as a warning in the distro log (`Dropping payload`, at most once per second with the number of payloads dropped since the previous warning). Heavy bursts of requests can therefore lose some telemetry. `OTEL_PHP_COORDINATOR_QUEUE_SEND_TIMEOUT` makes the application wait for room in the queue, which loses less data but delays the application. See [Configuration](../reference/configuration.md).
- The distro log settings (log levels, log features and the log file) are shared by all threads of a process. If threads of one process are configured differently, for example by different virtual hosts, the setting applied last wins for all of them. The same applies to `OTEL_PHP_COORDINATOR_QUEUE_SEND_TIMEOUT`.
- With inferred spans enabled, every thread that runs a request with inferred spans enabled gets its own sampling thread. The inferred spans hooks are installed once per process, and a thread with inferred spans disabled does not run them. When inferred spans get enabled after the start (for example by remote configuration), the hooks are installed while other threads may be running PHP code. The engine reads the hook pointers without synchronization; this was not observed to cause problems in tests on x86-64 and was not tested on arm64.

## `xdebug`

Running with `xdebug` is not recommended in production and may cause stability or memory issues in instrumented processes.

## File-based configuration (`OTEL_CONFIG_FILE`)

When using file-based (declarative) configuration:

- Remote configuration (OpAMP) is not available — file-based and remote configuration are mutually exclusive.
- Resource detectors registered via `Registry::registerResourceDetector()` (e.g., cloud provider detectors from `opentelemetry-php-contrib`) are not automatically active. They must provide a `ComponentProvider` and be explicitly listed in the YAML `resource.detection/development.detectors` section.
- The distro ships a built-in `distro` detector for `telemetry.distro.name` and `telemetry.distro.version` attributes. See [Configuration](../reference/configuration.md#distro-resource-detector) for usage.
- Environment variable substitution (`${VAR_NAME}`) in YAML files relies on `$_SERVER` to read values. In web server contexts (Apache, nginx+FPM), process environment variables are not automatically available in `$_SERVER`. To use `${VAR_NAME}` substitution in your YAML configuration, ensure the variables are exposed to PHP:
  - **Apache (mod_php)**: Use `PassEnv VAR_NAME` or `SetEnv VAR_NAME value` in your virtual host configuration.
  - **PHP-FPM**: Set `env[VAR_NAME] = value` in your FPM pool configuration, or set `clear_env = no` to pass all process environment variables.
  - Alternatively, hardcode values directly in the YAML file instead of using `${VAR_NAME}` substitution.
