/* SPDX-License-Identifier: MIT */
#include "cadb/task.h"
#include "cadb_internal.h"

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
                               cadb_task_stage_t stage,
                               cadb_task_state_t state, cadb_err_t result,
                               cadb_err_t cleanup_result)
{
    cadb_task_info_t update;

    if (runner == NULL || runner->config.update == NULL) {
        return;
    }
    update.task_id = task_id;
    update.kind = CADB_TASK_INSTALL_APK;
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

    if (config == NULL || out_runner == NULL || config->adb == NULL ||
        config->sync == NULL) {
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

    if (runner == NULL || request == NULL || request->local_apk_path == NULL ||
        (request->install_output == NULL &&
         request->install_output_capacity > 0u) ||
        !cadb_is_safe_remote_path(request->remote_temp_path)) {
        err = CADB_ERR_INVALID_ARGUMENT;
        goto done;
    }

    stage = CADB_TASK_STAGE_FILE_TRANSFER;
    report_task_update(runner, task_id, stage, CADB_TASK_RUNNING, CADB_OK,
                       CADB_OK);
    err = cadb_sync_push_file_with_progress_ex(
        runner->config.sync, request->local_apk_path,
        request->remote_temp_path, 0644u,
        runner->config.progress != NULL ? forward_task_progress : NULL,
        &progress_context, cancel, &cleanup_err, &cleanup_attempted);
    if (err != CADB_OK) {
        if (cleanup_attempted) {
            report_task_update(runner, task_id, CADB_TASK_STAGE_CLEANUP,
                               CADB_TASK_RUNNING, err, cleanup_err);
        }
        goto done;
    }

    stage = CADB_TASK_STAGE_INSTALL_COMMAND;
    report_task_update(runner, task_id, stage, CADB_TASK_RUNNING, CADB_OK,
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
    report_task_update(runner, task_id, stage, CADB_TASK_RUNNING, CADB_OK,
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
        report_task_update(runner, task_id, out_task->stage, out_task->state,
                           out_task->result, out_task->cleanup_result);
    } else {
        cadb_task_state_t state =
            err == CADB_OK
                ? CADB_TASK_SUCCEEDED
                : ((err == CADB_ERR_CANCELLED) ? CADB_TASK_CANCELLED
                                               : CADB_TASK_FAILED);
        report_task_update(runner, task_id, stage, state, err, cleanup_err);
    }
    return err;
}
