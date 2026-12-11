#pragma once

namespace opentelemetry::php {
    // MINIT: once per process
    void processStartup( int moduleType, int moduleNumber );
    // per thread, idempotent: MINIT (main thread) and RINIT (other threads in ZTS)
    void threadStartup();
    // MSHUTDOWN: once per process
    void processShutdown( int moduleType, int moduleNumber );
} // namespace opentelemetry::php
