/* SPDX-License-Identifier: MIT */
#include "cadb/task.h"
#include "cadb/apps.h"
#include "cadb_internal.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct cadb_task_runner {
    cadb_task_config_t config;
    uint64_t next_id;
};

static void finish_task_with_id(cadb_task_info_t *out_task,
                                cadb_task_kind_t kind,
                                cadb_task_stage_t stage, cadb_err_t err,
                                uint64_t task_id)
{
    if (out_task != NULL) {
        out_task->task_id = task_id;
        out_task->kind = kind;
        out_task->result = err;
        out_task->state =
            (err == CADB_OK)
                ? CADB_TASK_SUCCEEDED
                : ((err == CADB_ERR_CANCELLED) ? CADB_TASK_CANCELLED
                                               : CADB_TASK_FAILED);
        out_task->stage = stage;
        out_task->cleanup_result = CADB_OK;
    }
}

static void report_task_update(cadb_task_runner_t *runner, uint64_t task_id,
                               cadb_task_kind_t kind,
                               cadb_task_stage_t stage,
                               cadb_task_state_t state, cadb_err_t result,
                               cadb_err_t cleanup_result)
{
    cadb_task_info_t update;

    if (runner == NULL || runner->config.update == NULL) {
        return;
    }
    update.task_id = task_id;
    update.kind = kind;
    update.state = state;
    update.result = result;
    update.stage = stage;
    update.cleanup_result = cleanup_result;
    runner->config.update(runner->config.progress_context, &update);
}

static void finish_task(cadb_task_runner_t *runner, cadb_task_info_t *out_task,
                        cadb_task_kind_t kind, cadb_task_stage_t stage,
                        cadb_err_t err)
{
    uint64_t task_id = runner != NULL ? runner->next_id++ : 0u;
    finish_task_with_id(out_task, kind, stage, err, task_id);
}

typedef struct task_progress_context {
    cadb_task_runner_t *runner;
    uint64_t task_id;
} task_progress_context_t;

static cadb_err_t forward_task_progress(void *context,
                                        const cadb_progress_t *progress)
{
    task_progress_context_t *task_context = context;

    if (task_context == NULL || task_context->runner == NULL ||
        task_context->runner->config.progress == NULL) {
        return CADB_OK;
    }
    return task_context->runner->config.progress(
        task_context->runner->config.progress_context, task_context->task_id,
        progress);
}

static cadb_err_t run_shell(cadb_task_runner_t *runner, const char *command,
                            uint8_t *output, size_t capacity,
                            size_t *out_length,
                            cadb_shell_v2_result_t *out_result,
                            const cadb_cancel_t *cancel)
{
    cadb_shell_v2_result_t result = {0};
    cadb_shell_v2_result_t *result_out =
        out_result != NULL ? out_result : &result;
    cadb_err_t err;

    err = cadb_exec_shell_v2(runner->config.adb, command, output, capacity,
                             NULL, 0u, result_out, cancel);
    if (err != CADB_OK) {
        return err;
    }
    if (out_length != NULL) {
        *out_length = result_out->stdout_length;
    }
    if (result_out->exit_code < 0) {
        return CADB_ERR_PROTOCOL;
    }
    if (result_out->exit_code != 0) {
        return CADB_ERR_COMMAND_FAILED;
    }
    return CADB_OK;
}

static void copy_next_line(char *destination, size_t capacity,
                           const uint8_t *source, size_t length,
                           size_t *offset)
{
    size_t start;
    size_t end;
    size_t count;

    if (destination == NULL || capacity == 0u || offset == NULL ||
        *offset >= length) {
        return;
    }
    destination[0] = '\0';

    start = *offset;
    while (*offset < length && source[*offset] != '\r' &&
           source[*offset] != '\n') {
        ++(*offset);
    }
    end = *offset;

    count = end - start;
    if (count >= capacity) {
        count = capacity - 1u;
    }
    if (count > 0u) {
        memcpy(destination, source + start, count);
    }
    destination[count] = '\0';

    if (*offset < length) {
        uint8_t sep = source[(*offset)++];
        if (sep == '\r' && *offset < length && source[*offset] == '\n') {
            ++(*offset);
        }
    }
}

cadb_err_t cadb_task_runner_create(const cadb_task_config_t *config,
                                   cadb_task_runner_t **out_runner)
{
    cadb_task_runner_t *runner;

    if (config == NULL || out_runner == NULL || config->adb == NULL) {
        return CADB_ERR_INVALID_ARGUMENT;
    }
    *out_runner = NULL;

    runner = calloc(1, sizeof(*runner));
    if (runner == NULL) {
        return CADB_ERR_NO_MEMORY;
    }
    runner->config = *config;
    runner->next_id = 1u;

    *out_runner = runner;
    return CADB_OK;
}

void cadb_task_runner_destroy(cadb_task_runner_t *runner)
{
    free(runner);
}

cadb_err_t cadb_task_exec_command(cadb_task_runner_t *runner,
                                  const char *command,
                                  const cadb_cancel_t *cancel,
                                  cadb_task_info_t *out_task)
{
    cadb_err_t err;

    if (runner == NULL || command == NULL || *command == '\0' ||
        strchr(command, '\n') != NULL || strchr(command, '\r') != NULL) {
        err = CADB_ERR_INVALID_ARGUMENT;
    } else {
        err = run_shell(runner, command, NULL, 0u, NULL, NULL, cancel);
    }

    finish_task(runner, out_task, CADB_TASK_EXEC_COMMAND, CADB_TASK_STAGE_NONE,
                err);
    return err;
}

cadb_err_t cadb_task_send_key(cadb_task_runner_t *runner, uint32_t key_code,
                              const cadb_cancel_t *cancel,
                              cadb_task_info_t *out_task)
{
    char command[64];
    cadb_err_t err;

    if (runner == NULL || key_code > 1000u) {
        err = CADB_ERR_INVALID_ARGUMENT;
    } else {
        (void)snprintf(command, sizeof(command), "input keyevent %u",
                       (unsigned int)key_code);
        err = run_shell(runner, command, NULL, 0u, NULL, NULL, cancel);
    }

    finish_task(runner, out_task, CADB_TASK_SEND_KEY, CADB_TASK_STAGE_NONE,
                err);
    return err;
}

cadb_err_t cadb_task_send_text(cadb_task_runner_t *runner,
                               const char *utf8_text,
                               const cadb_cancel_t *cancel,
                               cadb_task_info_t *out_task)
{
    char command[2048];
    size_t used = 0;
    size_t i;
    cadb_err_t err = CADB_OK;

    if (runner == NULL || utf8_text == NULL || *utf8_text == '\0') {
        err = CADB_ERR_INVALID_ARGUMENT;
        goto done;
    }

    memcpy(command, "input text '", 12);
    used = 12;

    for (i = 0; utf8_text[i] != '\0'; ++i) {
        unsigned char ch = (unsigned char)utf8_text[i];
        if (ch < 0x20u || ch == 0x7fu) {
            err = CADB_ERR_INVALID_ARGUMENT;
            break;
        }
        if (ch == '\'') {
            if (used + 4u >= sizeof(command)) {
                err = CADB_ERR_INVALID_ARGUMENT;
                break;
            }
            command[used++] = '\'';
            command[used++] = '\\';
            command[used++] = '\'';
            command[used++] = '\'';
        } else {
            if (used + 1u >= sizeof(command)) {
                err = CADB_ERR_INVALID_ARGUMENT;
                break;
            }
            command[used++] = (char)ch;
        }
    }

    if (err == CADB_OK) {
        if (used + 2u > sizeof(command)) {
            err = CADB_ERR_INVALID_ARGUMENT;
            goto done;
        }
        command[used++] = '\'';
        command[used] = '\0';
        err = run_shell(runner, command, NULL, 0u, NULL, NULL, cancel);
    }

done:
    finish_task(runner, out_task, CADB_TASK_SEND_TEXT, CADB_TASK_STAGE_NONE,
                err);
    return err;
}

cadb_err_t cadb_task_query_device(cadb_task_runner_t *runner,
                                  const cadb_cancel_t *cancel,
                                  cadb_device_info_t *out_device)
{
    uint8_t response[2048];
    size_t length = 0;
    size_t offset = 0;
    cadb_err_t err;

    if (runner == NULL || out_device == NULL) {
        return CADB_ERR_INVALID_ARGUMENT;
    }
    memset(out_device, 0, sizeof(*out_device));

    err = run_shell(
        runner,
        "settings get global device_name;"
        "getprop ro.product.model;"
        "getprop ro.product.brand;"
        "getprop ro.product.manufacturer;"
        "getprop ro.build.version.release;"
        "getprop ro.build.version.sdk;"
        "getprop ro.product.cpu.abi;"
        "getprop ro.serialno;"
        "getprop ro.product.device",
        response, sizeof(response) - 1u, &length, NULL, cancel);
    if (err != CADB_OK) {
        return err;
    }
    if (length >= sizeof(response)) {
        return CADB_ERR_PROTOCOL;
    }

    copy_next_line(out_device->name, sizeof(out_device->name), response, length,
                   &offset);
    copy_next_line(out_device->model, sizeof(out_device->model), response,
                   length, &offset);
    copy_next_line(out_device->brand, sizeof(out_device->brand), response,
                   length, &offset);
    copy_next_line(out_device->manufacturer, sizeof(out_device->manufacturer),
                   response, length, &offset);
    copy_next_line(out_device->android_version,
                   sizeof(out_device->android_version), response, length,
                   &offset);
    copy_next_line(out_device->api_level, sizeof(out_device->api_level),
                   response, length, &offset);
    copy_next_line(out_device->architecture, sizeof(out_device->architecture),
                   response, length, &offset);
    copy_next_line(out_device->serial, sizeof(out_device->serial), response,
                   length, &offset);
    copy_next_line(out_device->device, sizeof(out_device->device), response,
                   length, &offset);

    if (strcmp(out_device->name, "null") == 0) {
        out_device->name[0] = '\0';
    }
    if (out_device->name[0] == '\0') {
        size_t model_len = strlen(out_device->model);
        if (model_len >= sizeof(out_device->name)) {
            model_len = sizeof(out_device->name) - 1u;
        }
        memcpy(out_device->name, out_device->model, model_len);
        out_device->name[model_len] = '\0';
    }

    out_device->kind = CADB_DEVICE_KIND_GENERIC_LAN;
    out_device->state = CADB_DEVICE_READY;
    return CADB_OK;
}

cadb_err_t cadb_task_install_apk(cadb_task_runner_t *runner,
                                 const cadb_install_apk_request_t *request,
                                 const cadb_cancel_t *cancel,
                                 cadb_task_info_t *out_task)
{
    cadb_err_t err;
    cadb_err_t cleanup_err = CADB_OK;
    cadb_task_stage_t stage = CADB_TASK_STAGE_NONE;
    cadb_task_stage_t primary_stage = CADB_TASK_STAGE_NONE;
    bool cleanup_attempted = false;
    char command[1400];
    uint8_t response[2048];
    size_t length = 0;
    uint64_t task_id = runner != NULL ? runner->next_id++ : 0u;
    task_progress_context_t progress_context = {runner, task_id};
    cadb_shell_v2_result_t shell_result = {0};

    if (request != NULL && request->install_output_length != NULL) {
        *request->install_output_length = 0;
    }
    if (request != NULL && request->install_output_truncated != NULL) {
        *request->install_output_truncated = false;
    }
    if (request != NULL && request->install_output != NULL &&
        request->install_output_capacity > 0u) {
        request->install_output[0] = '\0';
    }

    if (runner == NULL || runner->config.sync == NULL || request == NULL ||
        request->local_apk_path == NULL ||
        (request->install_output == NULL &&
         request->install_output_capacity > 0u) ||
        !cadb_is_safe_remote_path(request->remote_temp_path)) {
        err = CADB_ERR_INVALID_ARGUMENT;
        goto done;
    }

    stage = CADB_TASK_STAGE_FILE_TRANSFER;
    report_task_update(runner, task_id, CADB_TASK_INSTALL_APK, stage, CADB_TASK_RUNNING, CADB_OK,
                       CADB_OK);
    err = cadb_sync_push_file_with_progress_ex(
        runner->config.sync, request->local_apk_path,
        request->remote_temp_path, 0644u,
        runner->config.progress != NULL ? forward_task_progress : NULL,
        &progress_context, cancel, &cleanup_err, &cleanup_attempted);
    if (err != CADB_OK) {
        if (cleanup_attempted) {
            report_task_update(runner, task_id, CADB_TASK_INSTALL_APK, CADB_TASK_STAGE_CLEANUP,
                               CADB_TASK_RUNNING, err, cleanup_err);
        }
        goto done;
    }

    stage = CADB_TASK_STAGE_INSTALL_COMMAND;
    report_task_update(runner, task_id, CADB_TASK_INSTALL_APK, stage, CADB_TASK_RUNNING, CADB_OK,
                       CADB_OK);
    if (snprintf(command, sizeof(command), "pm install -r -- %s",
                 request->remote_temp_path) >= (int)sizeof(command)) {
        err = CADB_ERR_INVALID_ARGUMENT;
        goto cleanup;
    }

    err = run_shell(runner, command, response, sizeof(response), &length,
                    &shell_result, cancel);
    if (err == CADB_ERR_COMMAND_FAILED) {
        err = CADB_ERR_INSTALL;
    }

    if (request->install_output != NULL &&
        request->install_output_capacity > 0u) {
        size_t copied = length < request->install_output_capacity - 1u
                            ? length
                            : request->install_output_capacity - 1u;
        if (copied > 0u) {
            memcpy(request->install_output, response, copied);
        }
        request->install_output[copied] = '\0';
        if (request->install_output_length != NULL) {
            *request->install_output_length = copied;
        }
        if (request->install_output_truncated != NULL) {
            *request->install_output_truncated = shell_result.stdout_truncated ||
                                                 copied < length;
        }
    } else if (request->install_output_truncated != NULL) {
        *request->install_output_truncated =
            shell_result.stdout_total_bytes > 0u;
    }

    if (err == CADB_OK) {
        stage = CADB_TASK_STAGE_COMPLETE;
    }

cleanup:
    primary_stage = stage;
    stage = CADB_TASK_STAGE_CLEANUP;
    report_task_update(runner, task_id, CADB_TASK_INSTALL_APK, stage, CADB_TASK_RUNNING, CADB_OK,
                       CADB_OK);
    cleanup_err = cadb_sync_remove_remote(runner->config.sync,
                                          request->remote_temp_path, NULL);
    if (err == CADB_OK && cleanup_err != CADB_OK) {
        err = cleanup_err;
        stage = CADB_TASK_STAGE_CLEANUP;
    } else {
        stage = primary_stage;
    }
    if (err == CADB_OK) {
        stage = CADB_TASK_STAGE_COMPLETE;
    }
done:
    finish_task_with_id(out_task, CADB_TASK_INSTALL_APK, stage, err, task_id);
    if (out_task != NULL) {
        out_task->cleanup_result = cleanup_err;
        report_task_update(runner, task_id, CADB_TASK_INSTALL_APK, out_task->stage, out_task->state,
                           out_task->result, out_task->cleanup_result);
    } else {
        cadb_task_state_t state =
            err == CADB_OK
                ? CADB_TASK_SUCCEEDED
                : ((err == CADB_ERR_CANCELLED) ? CADB_TASK_CANCELLED
                                               : CADB_TASK_FAILED);
        report_task_update(runner, task_id, CADB_TASK_INSTALL_APK, stage, state, err, cleanup_err);
    }
    return err;
}

#define CADB_APP_LIST_CAPTURE_CAPACITY (64u * 1024u)

static bool valid_package_name(const char *value)
{
    const unsigned char *p = (const unsigned char *)value;
    bool segment_start = true;

    if (value == NULL || *value == '\0' || strlen(value) >=
        CADB_APP_PACKAGE_NAME_CAPACITY) {
        return false;
    }
    for (; *p != '\0'; ++p) {
        if (*p == '.') {
            if (segment_start) {
                return false;
            }
            segment_start = true;
        } else if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                   (*p >= '0' && *p <= '9') || *p == '_') {
            if (segment_start && *p >= '0' && *p <= '9') {
                return false;
            }
            segment_start = false;
        } else {
            return false;
        }
    }
    return !segment_start;
}

static bool valid_app_keyword(const char *value)
{
    const unsigned char *p = (const unsigned char *)value;
    if (value == NULL) {
        return true;
    }
    if (strlen(value) >= CADB_APP_PACKAGE_NAME_CAPACITY) {
        return false;
    }
    for (; *p != '\0'; ++p) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '_' || *p == '.')) {
            return false;
        }
    }
    return true;
}

static bool package_in_listing(const uint8_t *data, size_t length,
                               const char *package_name)
{
    size_t offset = 0u;
    char line[CADB_APP_PACKAGE_NAME_CAPACITY + 32u];

    while (offset < length) {
        size_t start = offset;
        while (offset < length && data[offset] != '\n' && data[offset] != '\r') {
            ++offset;
        }
        size_t line_length = offset - start;
        if (line_length >= sizeof(line)) {
            return false;
        }
        memcpy(line, data + start, line_length);
        line[line_length] = '\0';
        if (strncmp(line, "package:", 8u) == 0) {
            char *name = line + 8u;
            char *space = strpbrk(name, " \t");
            if (space != NULL) {
                *space = '\0';
            }
            if (strcmp(name, package_name) == 0) {
                return true;
            }
        }
        while (offset < length && (data[offset] == '\n' || data[offset] == '\r')) {
            ++offset;
        }
    }
    return false;
}

static bool is_valid_package_listing(const uint8_t *data, size_t length,
                                     bool require_at_least_one)
{
    size_t offset = 0u;
    size_t package_count = 0u;
    char line[CADB_APP_PACKAGE_NAME_CAPACITY + 64u];

    while (offset < length) {
        size_t start = offset;
        char *name;
        char *space;
        while (offset < length && data[offset] != '\n' && data[offset] != '\r') {
            ++offset;
        }
        size_t line_length = offset - start;
        while (offset < length && (data[offset] == '\n' || data[offset] == '\r')) {
            ++offset;
        }
        if (line_length == 0u) continue;
        if (line_length >= sizeof(line)) return false;
        memcpy(line, data + start, line_length);
        line[line_length] = '\0';
        if (strncmp(line, "package:", 8u) != 0) return false;
        name = line + 8u;
        space = strpbrk(name, " \t");
        if (space != NULL) *space = '\0';
        if (!valid_package_name(name)) return false;
        ++package_count;
    }
    return !require_at_least_one || package_count > 0u;
}

static cadb_err_t get_package_listing(cadb_task_runner_t *runner,
                                      const char *command,
                                      uint8_t *buffer, size_t capacity,
                                      size_t *length, bool *truncated,
                                      const cadb_cancel_t *cancel)
{
    cadb_shell_v2_result_t shell_result = {0};
    cadb_err_t err = run_shell(runner, command, buffer, capacity, length,
                               &shell_result, cancel);
    if (truncated != NULL) {
        *truncated = shell_result.stdout_truncated;
    }
    return err;
}

static bool parse_package_line(const uint8_t *data, size_t length,
                               size_t *offset, cadb_app_info_t *app)
{
    char line[CADB_APP_PACKAGE_NAME_CAPACITY + 64u];
    size_t start = *offset;
    size_t end;
    size_t line_length;
    const char *version;

    while (*offset < length && data[*offset] != '\n' && data[*offset] != '\r') {
        ++*offset;
    }
    end = *offset;
    while (*offset < length && (data[*offset] == '\n' || data[*offset] == '\r')) {
        ++*offset;
    }
    line_length = end - start;
    if (line_length == 0u) {
        return true;
    }
    if (line_length >= sizeof(line)) {
        return false;
    }
    memcpy(line, data + start, line_length);
    line[line_length] = '\0';
    if (strncmp(line, "package:", 8u) != 0) {
        return false;
    }
    char *name = line + 8u;
    char *space = strpbrk(name, " \t");
    if (space != NULL) {
        *space = '\0';
        version = strstr(space + 1u, "versionCode:");
        if (version == NULL) {
            version = strstr(space + 1u, "versionCode=");
        }
        if (version != NULL) {
            const char *digits = version + 12u;
            char *tail = NULL;
            errno = 0;
            unsigned long long parsed = strtoull(digits, &tail, 10);
            if (errno != ERANGE && parsed != ULLONG_MAX && tail != digits &&
                (*tail == '\0' || *tail == ' ' || *tail == '\t')) {
                app->version_code = (uint64_t)parsed;
                app->available_fields |= CADB_APP_FIELD_VERSION_CODE;
            }
        }
    }
    if (!valid_package_name(name)) {
        return false;
    }
    memcpy(app->package_name, name, strlen(name) + 1u);
    return true;
}

static void copy_task_text(cadb_task_text_output_t *output,
                           const uint8_t *source, size_t source_length,
                           uint64_t source_total, bool source_truncated)
{
    size_t copied = 0u;
    if (output == NULL) {
        return;
    }
    output->length = 0u;
    output->truncated = source_truncated || source_total > source_length;
    if (output->data == NULL || output->capacity == 0u) {
        output->truncated = output->truncated || source_total > 0u;
        return;
    }
    copied = source_length < output->capacity - 1u
                 ? source_length
                 : output->capacity - 1u;
    if (copied > 0u) {
        memcpy(output->data, source, copied);
    }
    output->data[copied] = '\0';
    output->length = copied;
    output->truncated = output->truncated || copied < source_length ||
                        source_total > copied;
}

static cadb_err_t run_app_mutation(cadb_task_runner_t *runner,
                                   const cadb_app_operation_t *request,
                                   const char *operation,
                                   cadb_task_kind_t kind,
                                   cadb_task_stage_t stage,
                                   cadb_task_command_output_t *out_output,
                                   const cadb_cancel_t *cancel,
                                   cadb_task_info_t *out_task)
{
    uint8_t system_packages[CADB_APP_LIST_CAPTURE_CAPACITY];
    uint8_t stdout_buffer[4096];
    uint8_t stderr_buffer[4096];
    size_t system_length = 0u;
    bool system_truncated = false;
    char command[CADB_APP_PACKAGE_NAME_CAPACITY + 64u];
    cadb_shell_v2_result_t shell_result = {0};
    cadb_err_t err;
    uint64_t task_id = runner != NULL ? runner->next_id++ : 0u;

    if (out_output != NULL) {
        out_output->exit_code = -1;
        if (out_output->stdout_output.data != NULL && out_output->stdout_output.capacity > 0u) {
            out_output->stdout_output.data[0] = '\0';
        }
        if (out_output->stderr_output.data != NULL && out_output->stderr_output.capacity > 0u) {
            out_output->stderr_output.data[0] = '\0';
        }
        out_output->stdout_output.length = 0u;
        out_output->stderr_output.length = 0u;
        out_output->stdout_output.truncated = false;
        out_output->stderr_output.truncated = false;
    }
    if (runner == NULL || request == NULL ||
        !valid_package_name(request->package_name) ||
        (out_output != NULL &&
         ((out_output->stdout_output.data == NULL && out_output->stdout_output.capacity > 0u) ||
          (out_output->stderr_output.data == NULL && out_output->stderr_output.capacity > 0u)))) {
        err = CADB_ERR_INVALID_ARGUMENT;
        goto done;
    }

    report_task_update(runner, task_id, kind, stage, CADB_TASK_RUNNING,
                       CADB_OK, CADB_OK);
    if (!request->allow_system_apps) {
        err = get_package_listing(runner, "pm list packages -s", system_packages,
                                  sizeof(system_packages), &system_length,
                                  &system_truncated,
                                  cancel);
        if (err != CADB_OK) {
            goto done;
        }
        if (system_truncated) {
            err = CADB_ERR_PROTOCOL;
            goto done;
        }
        if (!is_valid_package_listing(system_packages, system_length, true)) {
            err = CADB_ERR_PROTOCOL;
            goto done;
        }
        if (package_in_listing(system_packages, system_length,
                               request->package_name)) {
            err = CADB_ERR_PERMISSION_DENIED;
            goto done;
        }
    }
    if (strcmp(operation, "uninstall") == 0) {
        (void)snprintf(command, sizeof(command), "pm uninstall --user 0 %s",
                       request->package_name);
    } else if (strcmp(operation, "enable") == 0) {
        (void)snprintf(command, sizeof(command), "pm enable --user 0 %s",
                       request->package_name);
    } else {
        (void)snprintf(command, sizeof(command), "pm disable-user --user 0 %s",
                       request->package_name);
    }
    err = cadb_exec_shell_v2(runner->config.adb, command, stdout_buffer,
                             sizeof(stdout_buffer), stderr_buffer,
                             sizeof(stderr_buffer), &shell_result, cancel);
    if (err == CADB_OK) {
        if (out_output != NULL) {
            out_output->exit_code = shell_result.exit_code;
            copy_task_text(&out_output->stdout_output, stdout_buffer,
                           shell_result.stdout_length,
                           shell_result.stdout_total_bytes,
                           shell_result.stdout_truncated);
            copy_task_text(&out_output->stderr_output, stderr_buffer,
                           shell_result.stderr_length,
                           shell_result.stderr_total_bytes,
                           shell_result.stderr_truncated);
        }
        if (shell_result.exit_code < 0) {
            err = CADB_ERR_PROTOCOL;
        } else if (shell_result.exit_code != 0) {
            err = CADB_ERR_COMMAND_FAILED;
        }
    }
done:
    finish_task_with_id(out_task, kind,
                        err == CADB_OK ? CADB_TASK_STAGE_COMPLETE : stage,
                        err, task_id);
    cadb_task_info_t final_task;
    finish_task_with_id(&final_task, kind,
                        err == CADB_OK ? CADB_TASK_STAGE_COMPLETE : stage,
                        err, task_id);
    report_task_update(runner, task_id, kind, final_task.stage,
                       final_task.state, err, CADB_OK);
    return err;
}

static cadb_err_t task_mutate_app(cadb_task_runner_t *runner,
                                  const cadb_app_operation_t *request,
                                  const char *operation,
                                  cadb_task_kind_t kind,
                                  cadb_task_stage_t stage,
                                  cadb_task_command_output_t *output,
                                  const cadb_cancel_t *cancel,
                                  cadb_task_info_t *task)
{
    return run_app_mutation(runner, request, operation, kind, stage, output,
                            cancel, task);
}

cadb_err_t cadb_task_uninstall_app(
    cadb_task_runner_t *runner, const cadb_app_operation_t *request,
    cadb_task_command_output_t *out_output, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task)
{
    return task_mutate_app(runner, request, "uninstall",
                           CADB_TASK_UNINSTALL_APP,
                           CADB_TASK_STAGE_UNINSTALL_APP, out_output, cancel,
                           out_task);
}

cadb_err_t cadb_task_enable_app(
    cadb_task_runner_t *runner, const cadb_app_operation_t *request,
    cadb_task_command_output_t *out_output, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task)
{
    return task_mutate_app(runner, request, "enable", CADB_TASK_ENABLE_APP,
                           CADB_TASK_STAGE_ENABLE_APP, out_output, cancel,
                           out_task);
}

cadb_err_t cadb_task_disable_app(
    cadb_task_runner_t *runner, const cadb_app_operation_t *request,
    cadb_task_command_output_t *out_output, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task)
{
    return task_mutate_app(runner, request, "disable", CADB_TASK_DISABLE_APP,
                           CADB_TASK_STAGE_DISABLE_APP, out_output, cancel,
                           out_task);
}

cadb_err_t cadb_task_query_apps(
    cadb_task_runner_t *runner, const cadb_app_query_t *query,
    cadb_app_info_t *apps, size_t apps_capacity, size_t *out_count,
    bool *out_truncated, const cadb_cancel_t *cancel,
    cadb_task_info_t *out_task)
{
    uint8_t listing[CADB_APP_LIST_CAPTURE_CAPACITY];
    uint8_t system_listing[CADB_APP_LIST_CAPTURE_CAPACITY];
    uint8_t enabled_listing[CADB_APP_LIST_CAPTURE_CAPACITY];
    size_t listing_length = 0u, system_length = 0u, enabled_length = 0u;
    size_t limit, count = 0u, offset = 0u;
    bool truncated = false, capture_truncated = false;
    bool listing_capture_truncated = false;
    cadb_err_t err;
    cadb_task_stage_t stage = CADB_TASK_STAGE_QUERY_APPS;
    uint64_t task_id = runner != NULL ? runner->next_id++ : 0u;

    if (out_count != NULL) *out_count = 0u;
    if (out_truncated != NULL) *out_truncated = false;
    if (runner == NULL || query == NULL || out_count == NULL ||
        (apps == NULL && apps_capacity != 0u) ||
        !valid_app_keyword(query->keyword) ||
        query->system_filter < CADB_APP_FILTER_ALL ||
        query->system_filter > CADB_APP_FILTER_USER_ONLY ||
        query->max_results > CADB_APP_QUERY_MAX_LIMIT) {
        err = CADB_ERR_INVALID_ARGUMENT;
        goto done;
    }
    limit = query->max_results == 0u ? CADB_APP_QUERY_DEFAULT_LIMIT
                                     : query->max_results;
    report_task_update(runner, task_id, CADB_TASK_QUERY_APPS, stage,
                       CADB_TASK_RUNNING, CADB_OK, CADB_OK);
    err = get_package_listing(runner, "pm list packages --show-versioncode",
                              listing, sizeof(listing), &listing_length,
                              &listing_capture_truncated, cancel);
    if (err == CADB_ERR_COMMAND_FAILED) {
        err = get_package_listing(runner, "pm list packages", listing,
                                  sizeof(listing), &listing_length,
                                  &listing_capture_truncated, cancel);
    }
    if (err != CADB_OK) goto done;
    err = get_package_listing(runner, "pm list packages -s", system_listing,
                              sizeof(system_listing), &system_length,
                              &capture_truncated,
                              cancel);
    if (err != CADB_OK) goto done;
    if (capture_truncated) {
        err = CADB_ERR_PROTOCOL;
        goto done;
    }
    if (listing_length > 0u &&
        !is_valid_package_listing(system_listing, system_length, true)) {
        err = CADB_ERR_PROTOCOL;
        goto done;
    }
    err = get_package_listing(runner, "pm list packages -e", enabled_listing,
                              sizeof(enabled_listing), &enabled_length,
                              &capture_truncated,
                              cancel);
    if (err != CADB_OK) goto done;
    if (capture_truncated) {
        err = CADB_ERR_PROTOCOL;
        goto done;
    }
    if (listing_length > 0u &&
        !is_valid_package_listing(enabled_listing, enabled_length, true)) {
        err = CADB_ERR_PROTOCOL;
        goto done;
    }
    truncated = listing_capture_truncated;
    while (offset < listing_length) {
        cadb_app_info_t app;
        if (listing_capture_truncated) {
            size_t tail = offset;
            while (tail < listing_length && listing[tail] != '\n' &&
                   listing[tail] != '\r') {
                ++tail;
            }
            if (tail == listing_length) {
                truncated = true;
                break;
            }
        }
        memset(&app, 0, sizeof(app));
        if (!parse_package_line(listing, listing_length, &offset, &app)) {
            err = CADB_ERR_PROTOCOL;
            goto done;
        }
        if (app.package_name[0] == '\0') continue;
        app.is_system_app = package_in_listing(system_listing, system_length,
                                               app.package_name);
        app.is_enabled = package_in_listing(enabled_listing, enabled_length,
                                            app.package_name);
        app.available_fields |= CADB_APP_FIELD_SYSTEM_STATUS |
                                CADB_APP_FIELD_ENABLED;
        if ((query->system_filter == CADB_APP_FILTER_SYSTEM_ONLY &&
             !app.is_system_app) ||
            (query->system_filter == CADB_APP_FILTER_USER_ONLY &&
             app.is_system_app) ||
            (query->keyword != NULL &&
             strstr(app.package_name, query->keyword) == NULL)) {
            continue;
        }
        if (count >= apps_capacity || count >= limit) {
            truncated = true;
            continue;
        }
        apps[count++] = app;
    }
    err = CADB_OK;
done:
    if (err != CADB_OK) {
        count = 0u;
        truncated = false;
    }
    if (out_count != NULL) {
        *out_count = count;
    }
    if (out_truncated != NULL) *out_truncated = truncated;
    finish_task_with_id(out_task, CADB_TASK_QUERY_APPS,
                        err == CADB_OK ? CADB_TASK_STAGE_COMPLETE : stage,
                        err, task_id);
    cadb_task_info_t final_task;
    finish_task_with_id(&final_task, CADB_TASK_QUERY_APPS,
                        err == CADB_OK ? CADB_TASK_STAGE_COMPLETE : stage,
                        err, task_id);
    report_task_update(runner, task_id, CADB_TASK_QUERY_APPS, final_task.stage,
                       final_task.state, err, CADB_OK);
    return err;
}
