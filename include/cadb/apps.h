/* SPDX-License-Identifier: MIT */
#ifndef CADB_APPS_H
#define CADB_APPS_H

#include "cadb/task.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CADB_APP_PACKAGE_NAME_CAPACITY 256u
#define CADB_APP_LABEL_CAPACITY 256u
#define CADB_APP_VERSION_NAME_CAPACITY 128u
#define CADB_APP_QUERY_DEFAULT_LIMIT 256u
#define CADB_APP_QUERY_MAX_LIMIT 4096u

typedef enum cadb_app_system_filter {
    CADB_APP_FILTER_ALL = 0,
    CADB_APP_FILTER_SYSTEM_ONLY = 1,
    CADB_APP_FILTER_USER_ONLY = 2
} cadb_app_system_filter_t;

typedef enum cadb_app_field {
    CADB_APP_FIELD_LABEL = 1u << 0,
    CADB_APP_FIELD_VERSION_NAME = 1u << 1,
    CADB_APP_FIELD_VERSION_CODE = 1u << 2,
    CADB_APP_FIELD_SYSTEM_STATUS = 1u << 3,
    CADB_APP_FIELD_ENABLED = 1u << 4
} cadb_app_field_t;

/**
 * Installed application information. A field is trustworthy only when its
 * CADB_APP_FIELD_* bit is set in available_fields. Unavailable strings are
 * empty, version_code is zero, and booleans are false.
 */
typedef struct cadb_app_info {
    char package_name[CADB_APP_PACKAGE_NAME_CAPACITY];
    char label[CADB_APP_LABEL_CAPACITY];
    char version_name[CADB_APP_VERSION_NAME_CAPACITY];
    uint64_t version_code;
    bool is_system_app;
    bool is_enabled;
    uint32_t available_fields;
} cadb_app_info_t;

/**
 * Application query options.
 * - keyword is an optional package-name substring, not an application label.
 * - max_results == 0 selects CADB_APP_QUERY_DEFAULT_LIMIT.
 * - max_results must not exceed CADB_APP_QUERY_MAX_LIMIT.
 */
typedef struct cadb_app_query {
    const char *keyword;
    cadb_app_system_filter_t system_filter;
    size_t max_results;
} cadb_app_query_t;

/**
 * Common request for an application mutation.
 * System applications are refused unless allow_system_apps is true. Since the
 * stock shell cannot reliably distinguish critical from non-critical system
 * packages, the default protects every package identified as a system app.
 */
typedef struct cadb_app_operation {
    const char *package_name;
    bool allow_system_apps;
} cadb_app_operation_t;

/** Caller-owned text output buffer. length excludes the trailing NUL. */
typedef struct cadb_task_text_output {
    char *data;
    size_t capacity;
    size_t length;
    bool truncated;
} cadb_task_text_output_t;

/** Shell v2 output from an application mutation. exit_code is -1 if absent. */
typedef struct cadb_task_command_output {
    cadb_task_text_output_t stdout_output;
    cadb_task_text_output_t stderr_output;
    int exit_code;
} cadb_task_command_output_t;

/**
 * Lists installed packages for the device's primary user (user 0). Package
 * labels and version names are currently unavailable through the stable shell
 * interface and their availability bits are therefore never set.
 * apps is caller-owned. The returned count is the number of records copied.
 * On error, out_count is zero and apps contents must be ignored.
 * out_truncated is true if more matches existed than could be returned or the
 * package listing exceeded cadb's bounded capture buffer. A truncated list
 * still returns CADB_OK; per-field availability remains independently marked.
 * apps may be NULL only when apps_capacity is zero. out_count is required.
 */
CADB_API cadb_err_t cadb_task_query_apps(
    cadb_task_runner_t *runner, const cadb_app_query_t *query,
    cadb_app_info_t *apps, size_t apps_capacity, size_t *out_count,
    bool *out_truncated, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task);

/**
 * Uninstalls a package for user 0, preserving device-side output on command
 * failure. When allow_system_apps is false, unknown system status is treated
 * as protected and the mutation is not issued.
 */
CADB_API cadb_err_t cadb_task_uninstall_app(
    cadb_task_runner_t *runner, const cadb_app_operation_t *request,
    cadb_task_command_output_t *out_output, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task);

/** Enables a package for user 0. */
CADB_API cadb_err_t cadb_task_enable_app(
    cadb_task_runner_t *runner, const cadb_app_operation_t *request,
    cadb_task_command_output_t *out_output, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task);

/** Disables a package for user 0. */
CADB_API cadb_err_t cadb_task_disable_app(
    cadb_task_runner_t *runner, const cadb_app_operation_t *request,
    cadb_task_command_output_t *out_output, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task);

#ifdef __cplusplus
}
#endif

#endif /* CADB_APPS_H */
