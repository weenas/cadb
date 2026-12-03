/* SPDX-License-Identifier: MIT */
#ifndef CADB_EXPORT_H
#define CADB_EXPORT_H

#if defined(CADB_STATIC)
#  define CADB_API
#elif defined(_WIN32) || defined(__CYGWIN__)
#  if defined(CADB_BUILDING_LIB)
#    define CADB_API __declspec(dllexport)
#  else
#    define CADB_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define CADB_API __attribute__((visibility("default")))
#else
#  define CADB_API
#endif

#endif /* CADB_EXPORT_H */
