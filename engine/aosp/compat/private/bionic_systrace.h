#pragma once
/* Android tracing is disabled; this class never participates in locking. */
class ScopedTrace { public: explicit ScopedTrace(const char*) {} };
