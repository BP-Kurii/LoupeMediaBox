#pragma once

#include <QtCore/qglobal.h>

#if defined(LMB_QT_SHARED)
#  if defined(LMB_QT_BUILDING)
#    define LMB_QT_API Q_DECL_EXPORT
#  else
#    define LMB_QT_API Q_DECL_IMPORT
#  endif
#else
#  define LMB_QT_API
#endif
