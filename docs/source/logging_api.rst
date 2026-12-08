VGF Logging C++ API
===================

The core API accepts a nonthrowing callback and optional caller-owned context:

.. code-block:: cpp

  #include "vgf/logging.hpp"

  void logMessage(mlsdk::vgflib::logging::LogLevel level,
                  const std::string& message, void* userData) noexcept {
      // Forward to a nonthrowing application logger.
  }

  mlsdk::vgflib::logging::EnableLogging(logMessage);
  mlsdk::vgflib::logging::DisableLogging();

For existing handlers that may throw, include ``vgf-utils/logging.hpp``, link
``vgf-utils``, and use ``mlsdk::vgfutils::logging::EnableLogging(handler)`` and
``DisableLogging()`` instead. The utility owns the callable and drops messages
whose handler throws. Callback lifetime and synchronization requirements are
documented in the headers.

Logging API reference
---------------------

.. doxygengroup:: VGFLoggingAPI
    :project: MLSDK
    :content-only:
