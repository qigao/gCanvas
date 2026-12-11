#include "tui_async.h"
#include "tui.h"
#include "tui_async_wait_internal.h"
#include "tui_app_internal.h"
#include "tui_terminal_internal.h"

#ifdef _WIN32
#include <windows.h>
#define NO_INPUT_HANDLE ((intptr_t)0)
#else
#include <unistd.h>
#define NO_INPUT_HANDLE ((intptr_t)-1)
#endif


#include <threads/threads.h>

#include <stdio.h>
#include <string.h>

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "CHECK failed at %s:%d: %s\n",                  \
                    __FILE__, __LINE__, #condition);                         \
            return 1;                                                        \
        }                                                                    \
    } while (0)

typedef struct producer_payload {
    uint32_t producer_id;
    uint32_t ordinal;
} producer_payload_t;

typedef struct producer_context {
    tui_async_queue_t *queue;
    uint32_t producer_id;
    uint32_t count;
    tui_async_status_t status;
    tui_async_status_t pop_status;
} producer_context_t;

enum {
    TEST_EVENT_TEXT = 1u,
    TEST_PRODUCERS = 4u,
    TEST_EVENTS_PER_PRODUCER = 32u,
    TEST_TOTAL_EVENTS = TEST_PRODUCERS * TEST_EVENTS_PER_PRODUCER
};

static void producer_entry(void *arg) {
    producer_context_t *context = (producer_context_t *)arg;
    tui_async_event_t event = {0};
    producer_payload_t payload = {0};

    context->pop_status = tui_async_queue_try_pop(
        context->queue, &event, &payload, sizeof(payload));
    if (context->pop_status != TUI_ASYNC_NOT_OWNER) {
        context->status = TUI_ASYNC_INVALID_ARGUMENT;
        return;
    }

    context->status = TUI_ASYNC_OK;
    for (uint32_t i = 0; i < context->count; ++i) {
        producer_payload_t message = {context->producer_id, i};
        uint64_t sequence = 0u;
        context->status = tui_async_queue_post(
            context->queue, TEST_EVENT_TEXT, 17u, &message,
            sizeof(message), &sequence);
        if (context->status != TUI_ASYNC_OK || sequence == 0u) {
            if (context->status == TUI_ASYNC_OK) {
                context->status = TUI_ASYNC_SEQUENCE_EXHAUSTED;
            }
            return;
        }
    }
}

static int test_fifo_capacity_and_close(void) {
    const tui_async_queue_config_t invalid_capacity = {0u, 8u};
    const tui_async_queue_config_t invalid_payload = {2u, 0u};
    const tui_async_queue_config_t config = {2u, 8u};
    tui_async_queue_t *queue;
    tui_async_event_t event = {99u, 99u, 99u, 99u};
    tui_async_queue_stats_t stats;
    char first[] = "abc";
    const char second[] = "xy";
    char output[8] = {0};
    uint64_t sequence = 777u;

    CHECK(tui_async_queue_create(&invalid_capacity) == NULL);
    CHECK(tui_async_queue_create(&invalid_payload) == NULL);
    queue = tui_async_queue_create(&config);
    CHECK(queue != NULL);
    CHECK(tui_async_queue_is_owner(queue));
    CHECK(tui_async_queue_post(queue, 0u, 1u, first, 3u, NULL) ==
          TUI_ASYNC_INVALID_ARGUMENT);
    CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 1u, NULL, 1u, NULL) ==
          TUI_ASYNC_INVALID_ARGUMENT);
    CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 1u, first, 9u, NULL) ==
          TUI_ASYNC_INVALID_ARGUMENT);

    CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 7u, first, 3u,
                               &sequence) == TUI_ASYNC_OK);
    CHECK(sequence == 1u);
    first[0] = 'z'; /* The accepted payload is owned by the queue. */
    CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 8u, second, 2u,
                               &sequence) == TUI_ASYNC_OK);
    CHECK(sequence == 2u);
    sequence = 777u;
    CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 9u, second, 2u,
                               &sequence) == TUI_ASYNC_FULL);
    CHECK(sequence == 777u);

    CHECK(tui_async_queue_try_pop(queue, &event, output, 2u) ==
          TUI_ASYNC_BUFFER_TOO_SMALL);
    CHECK(event.type == 99u && event.sequence == 99u);
    CHECK(tui_async_queue_get_stats(queue, &stats) == TUI_ASYNC_OK);
    CHECK(stats.queued == 2u && stats.high_water == 2u);
    CHECK(stats.accepted == 2u && stats.rejected_full == 1u);
    CHECK(!stats.closed);

    CHECK(tui_async_queue_close(queue) == TUI_ASYNC_OK);
    CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 10u, second, 2u,
                               NULL) == TUI_ASYNC_CLOSED);
    CHECK(tui_async_queue_destroy(queue) == TUI_ASYNC_BUSY);

    CHECK(tui_async_queue_try_pop(queue, &event, output, sizeof(output)) ==
          TUI_ASYNC_OK);
    CHECK(event.type == TEST_EVENT_TEXT && event.generation == 7u);
    CHECK(event.sequence == 1u && event.payload_size == 3u);
    CHECK(memcmp(output, "abc", 3u) == 0);
    CHECK(tui_async_queue_try_pop(queue, &event, output, sizeof(output)) ==
          TUI_ASYNC_OK);
    CHECK(event.generation == 8u && event.sequence == 2u);
    CHECK(event.payload_size == 2u && memcmp(output, "xy", 2u) == 0);
    CHECK(tui_async_queue_try_pop(queue, &event, output, sizeof(output)) ==
          TUI_ASYNC_EMPTY);

    CHECK(tui_async_queue_get_stats(queue, &stats) == TUI_ASYNC_OK);
    CHECK(stats.closed && stats.queued == 0u);
    CHECK(stats.accepted == 2u && stats.rejected_full == 1u);
    CHECK(stats.rejected_closed == 1u);
    CHECK(tui_async_queue_destroy(queue) == TUI_ASYNC_OK);
    return 0;
}

static int test_concurrent_producers_and_owner_affinity(void) {
    const tui_async_queue_config_t config = {
        TEST_TOTAL_EVENTS, sizeof(producer_payload_t)};
    tui_async_queue_t *queue = tui_async_queue_create(&config);
    sync_thread_t threads[TEST_PRODUCERS] = {0};
    producer_context_t contexts[TEST_PRODUCERS];
    bool seen[TEST_PRODUCERS][TEST_EVENTS_PER_PRODUCER] = {{false}};
    uint32_t last_ordinal[TEST_PRODUCERS] = {0};
    bool have_last[TEST_PRODUCERS] = {false};
    tui_async_event_t event;
    producer_payload_t payload;
    tui_async_queue_stats_t stats;

    CHECK(queue != NULL);
    for (uint32_t i = 0; i < TEST_PRODUCERS; ++i) {
        contexts[i].queue = queue;
        contexts[i].producer_id = i;
        contexts[i].count = TEST_EVENTS_PER_PRODUCER;
        contexts[i].status = TUI_ASYNC_INVALID_ARGUMENT;
        contexts[i].pop_status = TUI_ASYNC_OK;
        CHECK(sync_thread_create(&threads[i], producer_entry,
                                  &contexts[i]) == 0);
    }
    for (uint32_t i = 0; i < TEST_PRODUCERS; ++i) {
        CHECK(sync_thread_join(&threads[i]) == 0);
        CHECK(contexts[i].status == TUI_ASYNC_OK);
        CHECK(contexts[i].pop_status == TUI_ASYNC_NOT_OWNER);
    }

    for (uint64_t expected_sequence = 1u;
         expected_sequence <= TEST_TOTAL_EVENTS; ++expected_sequence) {
        memset(&payload, 0, sizeof(payload));
        CHECK(tui_async_queue_try_pop(queue, &event, &payload,
                                      sizeof(payload)) == TUI_ASYNC_OK);
        CHECK(event.sequence == expected_sequence);
        CHECK(event.type == TEST_EVENT_TEXT && event.generation == 17u);
        CHECK(event.payload_size == sizeof(payload));
        CHECK(payload.producer_id < TEST_PRODUCERS);
        CHECK(payload.ordinal < TEST_EVENTS_PER_PRODUCER);
        CHECK(!seen[payload.producer_id][payload.ordinal]);
        if (have_last[payload.producer_id]) {
            CHECK(payload.ordinal > last_ordinal[payload.producer_id]);
        }
        seen[payload.producer_id][payload.ordinal] = true;
        last_ordinal[payload.producer_id] = payload.ordinal;
        have_last[payload.producer_id] = true;
    }

    CHECK(tui_async_queue_try_pop(queue, &event, &payload, sizeof(payload)) ==
          TUI_ASYNC_EMPTY);
    CHECK(tui_async_queue_get_stats(queue, &stats) == TUI_ASYNC_OK);
    CHECK(stats.accepted == TEST_TOTAL_EVENTS);
    CHECK(stats.high_water == TEST_TOTAL_EVENTS && stats.queued == 0u);
    CHECK(stats.rejected_full == 0u && !stats.closed);

    CHECK(tui_async_queue_close(queue) == TUI_ASYNC_OK);
    CHECK(tui_async_queue_destroy(queue) == TUI_ASYNC_OK);
    return 0;
}

/* A wake is a kernel notification, not an additional application queue. */
typedef struct delayed_post {
    tui_async_queue_t *queue;
    uint32_t delay_ms;
    tui_async_status_t result;
} delayed_post_t;

static void delayed_post_worker(void *arg) {
    delayed_post_t *ctx = (delayed_post_t *)arg;
    sleep_ms(ctx->delay_ms);
    const uint32_t payload = 0x12345678u;
    ctx->result = tui_async_queue_post(ctx->queue, TEST_EVENT_TEXT, 4u,
                                       &payload, sizeof(payload), NULL);
}

static void delayed_close_worker(void *arg) {
    delayed_post_t *ctx = (delayed_post_t *)arg;
    sleep_ms(ctx->delay_ms);
    ctx->result = tui_async_queue_close(ctx->queue);
}

static int test_real_kernel_wake_and_close(void) {
    const tui_async_queue_config_t config = {8u, 16u};
    tui_async_queue_t *queue = tui_async_queue_create(&config);
    tui_async_event_t event = {0};
    uint32_t payload = 0u;
    sync_thread_t thread = NULL;
    delayed_post_t producer = {queue, 5u, TUI_ASYNC_INVALID_ARGUMENT};
    CHECK(queue != NULL);
    CHECK(tui_async_wait_io(queue, NO_INPUT_HANDLE, 0) ==
          TUI_ASYNC_WAIT_TIMEOUT);

    CHECK(sync_thread_create(&thread, delayed_post_worker, &producer) == 0);
    CHECK(tui_async_wait_io(queue, NO_INPUT_HANDLE, 1000) ==
          TUI_ASYNC_WAIT_MESSAGE);
    CHECK(sync_thread_join(&thread) == 0);
    CHECK(producer.result == TUI_ASYNC_OK);
    CHECK(tui_async_queue_try_pop(queue, &event, &payload, sizeof(payload)) ==
          TUI_ASYNC_OK);
    CHECK(event.sequence == 1u && payload == 0x12345678u);

    /* Producer commits while the owner has not yet entered kernel wait. */
    producer.delay_ms = 0u;
    CHECK(sync_thread_create(&thread, delayed_post_worker, &producer) == 0);
    CHECK(sync_thread_join(&thread) == 0);
    CHECK(tui_async_wait_io(queue, NO_INPUT_HANDLE, 0) ==
          TUI_ASYNC_WAIT_MESSAGE);
    CHECK(tui_async_queue_try_pop(queue, &event, &payload, sizeof(payload)) ==
          TUI_ASYNC_OK);

    /* A closing producer must also wake a completely idle owner. */
    delayed_post_t closer = {queue, 5u, TUI_ASYNC_INVALID_ARGUMENT};
    CHECK(sync_thread_create(&thread, delayed_close_worker, &closer) == 0);
    CHECK(tui_async_wait_io(queue, NO_INPUT_HANDLE, 1000) ==
          TUI_ASYNC_WAIT_MESSAGE);
    CHECK(sync_thread_join(&thread) == 0);
    CHECK(closer.result == TUI_ASYNC_OK);
    CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 4u,
                               &payload, sizeof(payload), NULL) ==
          TUI_ASYNC_CLOSED);
    CHECK(tui_async_queue_destroy(queue) == TUI_ASYNC_OK);
    return 0;
}

static int test_native_input_and_wake_multiplex(void) {
    const tui_async_queue_config_t config = {2u, 8u};
    tui_async_queue_t *queue = tui_async_queue_create(&config);
    CHECK(queue != NULL);
#ifdef _WIN32
    HANDLE input = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(input != NULL);
    CHECK(SetEvent(input));
    CHECK(tui_async_wait_io(queue, (intptr_t)input, 1000) ==
          TUI_ASYNC_WAIT_INPUT);
    CHECK(ResetEvent(input));
    CHECK(CloseHandle(input));
#else
    int input[2];
    CHECK(pipe(input) == 0);
    const unsigned char byte = 'x';
    CHECK(write(input[1], &byte, 1u) == 1);
    CHECK(tui_async_wait_io(queue, (intptr_t)input[0], 1000) ==
          TUI_ASYNC_WAIT_INPUT);
    unsigned char read_byte = 0u;
    CHECK(read(input[0], &read_byte, 1u) == 1 && read_byte == byte);
    CHECK(close(input[0]) == 0);
    CHECK(close(input[1]) == 0);
#endif
    CHECK(tui_async_queue_close(queue) == TUI_ASYNC_OK);
    CHECK(tui_async_queue_destroy(queue) == TUI_ASYNC_OK);
    return 0;
}


#ifndef _WIN32
typedef struct signal_wake_writer {
    int result;
} signal_wake_writer_t;

static void signal_wake_write_worker(void *arg) {
    signal_wake_writer_t *ctx = (signal_wake_writer_t *)arg;
    sleep_ms(10u);
    /* POSIX raise() delivers to this worker thread, not the UI Owner. */
    ctx->result = raise(SIGWINCH);
}

/* A REAL SIGWINCH delivered to the worker must asynchronously write the
 * existing queue wake pipe. An idle Owner receives INTERRUPTED without
 * admitting a fake application message, even when select() has no timeout. */
static int test_signal_safe_idle_owner_resize_wake(void) {
    const tui_async_queue_config_t config = {2u, 8u};
    tui_async_queue_t *queue = tui_async_queue_create(&config);
    CHECK(queue != NULL);
    tui_terminal_t *term = tui_terminal_create();
    CHECK(term != NULL);
    CHECK(tui_terminal_sigwinch_install(term));
    const int fd = tui_async_queue_signal_wake_fd(queue);
    CHECK(fd >= 0);
    tui_terminal_sigwinch_set_wake_fd(fd);
    CHECK(tui_async_wait_io(queue, NO_INPUT_HANDLE, 0) ==
          TUI_ASYNC_WAIT_TIMEOUT);

    signal_wake_writer_t ctx = {-1};
    sync_thread_t thread = NULL;
    CHECK(sync_thread_create(&thread, signal_wake_write_worker, &ctx) == 0);
    CHECK(tui_async_wait_io(queue, NO_INPUT_HANDLE, 1000) ==
          TUI_ASYNC_WAIT_INTERRUPTED);
    CHECK(sync_thread_join(&thread) == 0);
    CHECK(ctx.result == 0);
    CHECK(tui_terminal_consume_resize_pending());
    CHECK(!tui_terminal_consume_resize_pending());

    tui_async_queue_stats_t stats = {0};
    CHECK(tui_async_queue_get_stats(queue, &stats) == TUI_ASYNC_OK);
    CHECK(stats.queued == 0u && stats.accepted == 0u);
    CHECK(tui_async_wait_io(queue, NO_INPUT_HANDLE, 0) ==
          TUI_ASYNC_WAIT_TIMEOUT);
    CHECK(tui_terminal_sigwinch_uninstall(term));
    tui_terminal_destroy(term);
    CHECK(tui_async_queue_close(queue) == TUI_ASYNC_OK);
    CHECK(tui_async_queue_destroy(queue) == TUI_ASYNC_OK);
    return 0;
}
#endif

typedef struct app_model {
    size_t updates;
    uint32_t last;
} app_model_t;

static bool app_keyboard(int msg, void *model) {
    (void)msg;
    (void)model;
    return true;
}
static void app_view(const void *model, tui_buffer_t *buffer) {
    (void)model;
    (void)buffer;
}
static int app_map(const tui_event_t *event) {
    (void)event;
    return -1;
}
static bool app_async_update(const tui_async_event_t *event,
                             const void *payload, void *model) {
    app_model_t *app = (app_model_t *)model;
    uint32_t value = 0u;
    if (event->payload_size != sizeof(value)) return false;
    memcpy(&value, payload, sizeof(value));
    app->updates++;
    app->last = value;
    return true;
}

static int test_owner_message_dispatch_batches(void) {
    app_model_t model = {0};
    tui_app_t *app = tui_app_create(&model, app_keyboard, app_view, app_map);
    CHECK(app != NULL);
    CHECK(tui_app_set_async_update(app, app_async_update));
    tui_async_queue_t *queue = tui_app_async_queue(app);
    CHECK(queue != NULL);
    app->needs_redraw = false;
    for (uint32_t i = 1u; i <= 5u; ++i) {
        CHECK(tui_async_queue_post(queue, TEST_EVENT_TEXT, 2u,
                    &i, sizeof(i), NULL) == TUI_ASYNC_OK);
    }
    CHECK(tui_app_pump_messages(app, 3u) == 3u);
    CHECK(model.updates == 3u && model.last == 3u);
    CHECK(app->needs_redraw);
    CHECK(tui_app_pump_messages(app, 32u) == 2u);
    CHECK(model.updates == 5u && model.last == 5u);
    CHECK(tui_app_pump_messages(app, 32u) == 0u);
    tui_app_destroy(app);
    return 0;
}

typedef struct render_probe {
    size_t updates;
    size_t views;
    size_t writes;
} render_probe_t;

static bool render_probe_write(tui_terminal_t *terminal,
                               const char *bytes, size_t size) {
    (void)terminal;
    (void)bytes;
    (void)size;
    /* There must be one terminal frame for a batch, not one per message. */
    return true;
}

static void render_probe_view(const void *context, tui_buffer_t *buffer) {
    render_probe_t *probe = (render_probe_t *)context;
    ++probe->views;
    tui_buffer_set(buffer, 0, 0, tui_cell('A', TUI_WHITE, TUI_BLACK));
    tui_buffer_set(buffer, 1, 0, tui_cell('B', TUI_WHITE, TUI_BLACK));
    tui_buffer_set(buffer, 2, 0, tui_cell('C', TUI_WHITE, TUI_BLACK));
}

static bool render_probe_update(const tui_async_event_t *event,
                                const void *payload, void *context) {
    render_probe_t *probe = (render_probe_t *)context;
    if (!event || !payload || event->payload_size != sizeof(uint32_t))
        return false;
    ++probe->updates;
    return true;
}

static int test_one_render_for_async_burst(void) {
    render_probe_t probe = {0};
    tui_app_t *app = tui_app_create(&probe, app_keyboard,
                                   render_probe_view, app_map);
    CHECK(app != NULL);
    CHECK(tui_app_set_async_update(app, render_probe_update));
    tui_terminal_t *term = app->terminal;
    term->width = 3;
    term->height = 1;
    term->front = tui_buffer_create(3, 1);
    term->back = tui_buffer_create(3, 1);
    CHECK(term->front && term->back);
    term->initialized = true;
    term->color_mode = TUI_COLOR_TRUECOLOR;
    term->write_output = render_probe_write;
    app->needs_redraw = false;
    for (uint32_t i = 0u; i < 10u; ++i) {
        CHECK(tui_async_queue_post(tui_app_async_queue(app), 1u, 1u,
                  &i, sizeof(i), NULL) == TUI_ASYNC_OK);
    }
    CHECK(tui_app_dispatch_once(app));
    CHECK(probe.updates == 10u && probe.views == 1u);
    CHECK(!app->needs_redraw);
    CHECK(tui_app_dispatch_once(app));
    CHECK(probe.views == 1u);

    /* Avoid physical terminal teardown in a synthetic output test. */
    term->initialized = false;
    tui_app_destroy(app);
    return 0;
}

/* Concurrent producers must settle before owner destruction. Close may
 * overlap try_post, but accepted work is never silently discarded. */
typedef struct racing_producer {
    tui_async_queue_t *queue;
    size_t accepted;
    size_t closed;
    size_t full;
    bool invalid;
} racing_producer_t;

static void racing_post_worker(void *arg) {
    racing_producer_t *ctx = (racing_producer_t *)arg;
    for (uint32_t n = 0u; n < 100u; ++n) {
        const tui_async_status_t status = tui_async_queue_post(
            ctx->queue, 1u, 1u, &n, sizeof(n), NULL);
        if (status == TUI_ASYNC_OK) ++ctx->accepted;
        else if (status == TUI_ASYNC_CLOSED) ++ctx->closed;
        else if (status == TUI_ASYNC_FULL) ++ctx->full;
        else ctx->invalid = true;
        if ((n % 11u) == 0u) sync_thread_yield();
    }
}

static int test_concurrent_close_preserves_admission(void) {
    const tui_async_queue_config_t config = {64u, sizeof(uint32_t)};
    tui_async_queue_t *queue = tui_async_queue_create(&config);
    CHECK(queue != NULL);
    sync_thread_t threads[4] = {0};
    racing_producer_t producers[4] = {{0}};
    for (size_t i = 0u; i < 4u; ++i) {
        producers[i].queue = queue;
        CHECK(sync_thread_create(&threads[i], racing_post_worker,
                                  &producers[i]) == 0);
    }
    sync_thread_yield();
    CHECK(tui_async_queue_close(queue) == TUI_ASYNC_OK);
    for (size_t i = 0u; i < 4u; ++i) {
        CHECK(sync_thread_join(&threads[i]) == 0);
    }
    size_t accepted = 0u, closed = 0u, full = 0u;
    for (size_t i = 0u; i < 4u; ++i) {
        CHECK(!producers[i].invalid);
        CHECK(producers[i].accepted + producers[i].closed +
              producers[i].full == 100u);
        accepted += producers[i].accepted;
        closed += producers[i].closed;
        full += producers[i].full;
    }
    tui_async_queue_stats_t stats = {0};
    CHECK(tui_async_queue_get_stats(queue, &stats) == TUI_ASYNC_OK);
    CHECK(stats.closed && stats.queued == accepted);
    CHECK(stats.accepted == accepted);
    CHECK(stats.rejected_full == full);
    CHECK(stats.rejected_closed == closed);
    uint64_t last_sequence = 0u;
    for (size_t i = 0u; i < accepted; ++i) {
        tui_async_event_t event = {0};
        uint32_t value = 0u;
        CHECK(tui_async_queue_try_pop(queue, &event, &value,
                                      sizeof(value)) == TUI_ASYNC_OK);
        CHECK(event.sequence == last_sequence + 1u);
        last_sequence = event.sequence;
    }
    CHECK(tui_async_queue_destroy(queue) == TUI_ASYNC_OK);
    return 0;
}

int main(void) {
    if (test_fifo_capacity_and_close() != 0) return 1;
    if (test_concurrent_producers_and_owner_affinity() != 0) return 1;
    if (test_real_kernel_wake_and_close() != 0) return 1;
    if (test_native_input_and_wake_multiplex() != 0) return 1;
#ifndef _WIN32
    if (test_signal_safe_idle_owner_resize_wake() != 0) return 1;
#endif
    if (test_owner_message_dispatch_batches() != 0) return 1;
    if (test_one_render_for_async_burst() != 0) return 1;
    if (test_concurrent_close_preserves_admission() != 0) return 1;
    puts("Tango async mailbox tests passed");
    return 0;
}
