#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TRACER_DROP_QUEUE_CAP 64
#define TRACER_DROP_MAX_PATH  4096

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_pipe[2] = { -1, -1 };
static char *g_queue[TRACER_DROP_QUEUE_CAP];
static size_t g_q_head = 0;
static size_t g_q_tail = 0;
static size_t g_q_count = 0;
static _Atomic int g_dragging_over = 0;

static void wake_pipe_locked(void) {
    if (g_pipe[1] >= 0) {
        uint8_t b = 1;
        ssize_t n;
        do {
            n = write(g_pipe[1], &b, 1);
        } while (n < 0 && errno == EINTR);
    }
}

static void drain_pipe(void) {
    pthread_mutex_lock(&g_mu);
    int rfd = g_pipe[0];
    if (rfd >= 0) {
        uint8_t buf[64];
        for (;;) {
            ssize_t n = read(rfd, buf, sizeof(buf));
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_mu);
}

static void set_dragging_over(int active) {
    int prev = atomic_exchange(&g_dragging_over, active ? 1 : 0);
    if (prev != (active ? 1 : 0)) {
        pthread_mutex_lock(&g_mu);
        wake_pipe_locked();
        pthread_mutex_unlock(&g_mu);
    }
}

static void enqueue_path(const char *utf8) {
    if (!utf8 || utf8[0] == '\0') return;
    size_t len = strlen(utf8);
    if (len == 0 || len > TRACER_DROP_MAX_PATH) return;

    char *copy = (char *)malloc(len + 1);
    if (!copy) return;
    memcpy(copy, utf8, len + 1);

    pthread_mutex_lock(&g_mu);
    if (g_q_count == TRACER_DROP_QUEUE_CAP) {
        free(g_queue[g_q_head]);
        g_queue[g_q_head] = NULL;
        g_q_head = (g_q_head + 1) % TRACER_DROP_QUEUE_CAP;
        g_q_count--;
    }
    g_queue[g_q_tail] = copy;
    g_q_tail = (g_q_tail + 1) % TRACER_DROP_QUEUE_CAP;
    g_q_count++;
    wake_pipe_locked();
    pthread_mutex_unlock(&g_mu);
}

static void clear_queue_locked(void) {
    for (size_t i = 0; i < TRACER_DROP_QUEUE_CAP; i++) {
        free(g_queue[i]);
        g_queue[i] = NULL;
    }
    g_q_head = 0;
    g_q_tail = 0;
    g_q_count = 0;
}

static int ensure_pipe_locked(void) {
    if (g_pipe[0] >= 0 && g_pipe[1] >= 0) return g_pipe[0];
    int fds[2] = { -1, -1 };
    if (pipe(fds) != 0) return -1;
    for (int i = 0; i < 2; i++) {
        int fl = fcntl(fds[i], F_GETFL, 0);
        if (fl >= 0) (void)fcntl(fds[i], F_SETFL, fl | O_NONBLOCK);
        int fdfl = fcntl(fds[i], F_GETFD, 0);
        if (fdfl >= 0) (void)fcntl(fds[i], F_SETFD, fdfl | FD_CLOEXEC);
    }
    g_pipe[0] = fds[0];
    g_pipe[1] = fds[1];
    return g_pipe[0];
}

#ifdef __APPLE__

#include <objc/message.h>
#include <objc/objc.h>
#include <objc/runtime.h>

extern id NSApp;

#define NS_DRAG_OP_NONE 0UL
#define NS_DRAG_OP_COPY 1UL

typedef id (*MsgId0)(id, SEL);
typedef id (*MsgId1)(id, SEL, id);
typedef id (*MsgId2)(id, SEL, id, id);
typedef id (*MsgIdCStr)(id, SEL, const char *);
typedef id (*MsgIdU64)(id, SEL, unsigned long);
typedef BOOL (*MsgBool0)(id, SEL);
typedef BOOL (*MsgBool1)(id, SEL, id);
typedef unsigned long (*MsgU64_0)(id, SEL);
typedef unsigned long (*MsgU64_1)(id, SEL, id);
typedef void (*MsgVoid0)(id, SEL);
typedef void (*MsgVoid1)(id, SEL, id);
typedef void (*MsgVoid2)(id, SEL, id, id);
typedef void (*MsgVoid4)(id, SEL, id, SEL, id, id);
typedef void (*MsgVoidU64)(id, SEL, unsigned long);
typedef const char *(*MsgCStr0)(id, SEL);

static Class g_hooked_win_class = Nil;
static Class g_hooked_view_class = Nil;
static Class g_hooked_delegate_class = Nil;
static id g_observer = nil;
static id g_registered_windows[16];
static size_t g_registered_win_count = 0;

static IMP g_orig_drag_entered = NULL;
static IMP g_orig_drag_updated = NULL;
static IMP g_orig_drag_exited = NULL;
static IMP g_orig_prepare_drag = NULL;
static IMP g_orig_perform_drag = NULL;
static IMP g_orig_conclude_drag = NULL;

static IMP g_orig_view_drag_entered = NULL;
static IMP g_orig_view_drag_updated = NULL;
static IMP g_orig_view_drag_exited = NULL;
static IMP g_orig_view_prepare_drag = NULL;
static IMP g_orig_view_perform_drag = NULL;
static IMP g_orig_view_conclude_drag = NULL;

static IMP g_orig_open_file = NULL;
static IMP g_orig_open_files = NULL;
static IMP g_orig_open_urls = NULL;

static id ns_string(const char *s) {
    Class cls = objc_getClass("NSString");
    if (!cls || !s) return nil;
    return ((MsgIdCStr)objc_msgSend)((id)cls, sel_registerName("stringWithUTF8String:"), s);
}

static id make_drag_types_array(void) {
    Class arr_cls = objc_getClass("NSMutableArray");
    if (!arr_cls) return nil;
    id arr = ((MsgId0)objc_msgSend)((id)arr_cls, sel_registerName("array"));
    if (!arr) return nil;
    id t1 = ns_string("public.file-url");
    id t2 = ns_string("NSFilenamesPboardType");
    if (t1) ((MsgVoid1)objc_msgSend)(arr, sel_registerName("addObject:"), t1);
    if (t2) ((MsgVoid1)objc_msgSend)(arr, sel_registerName("addObject:"), t2);
    return arr;
}

static int pasteboard_has_file_urls(id info) {
    if (!info) return 0;
    id pb = ((MsgId0)objc_msgSend)(info, sel_registerName("draggingPasteboard"));
    if (!pb) return 0;

    id types = ((MsgId0)objc_msgSend)(pb, sel_registerName("types"));
    if (!types) return 0;

    id t_fn = ns_string("NSFilenamesPboardType");
    if (t_fn && ((MsgBool1)objc_msgSend)(types, sel_registerName("containsObject:"), t_fn)) {
        id plist = ((MsgId1)objc_msgSend)(pb, sel_registerName("propertyListForType:"), t_fn);
        if (plist && ((MsgBool1)objc_msgSend)(plist, sel_registerName("respondsToSelector:"),
                (id)sel_registerName("count"))) {
            if (((MsgU64_0)objc_msgSend)(plist, sel_registerName("count")) > 0) {
                return 1;
            }
        }
    }

    id t_url = ns_string("public.file-url");
    if (t_url && ((MsgBool1)objc_msgSend)(types, sel_registerName("containsObject:"), t_url)) {
        Class url_cls = objc_getClass("NSURL");
        Class arr_cls = objc_getClass("NSArray");
        if (url_cls && arr_cls) {
            id classes = ((MsgId1)objc_msgSend)((id)arr_cls, sel_registerName("arrayWithObject:"), (id)url_cls);
            id objs = ((MsgId2)objc_msgSend)(pb, sel_registerName("readObjectsForClasses:options:"), classes, nil);
            if (objs) {
                unsigned long n = ((MsgU64_0)objc_msgSend)(objs, sel_registerName("count"));
                for (unsigned long i = 0; i < n; i++) {
                    id u = ((MsgIdU64)objc_msgSend)(objs, sel_registerName("objectAtIndex:"), i);
                    if (u && ((MsgBool0)objc_msgSend)(u, sel_registerName("isFileURL"))) {
                        return 1;
                    }
                }
            }
        }
        if (url_cls) {
            id url_str = ((MsgId1)objc_msgSend)(pb, sel_registerName("stringForType:"), t_url);
            if (url_str) {
                id u = ((MsgId1)objc_msgSend)((id)url_cls, sel_registerName("URLWithString:"), url_str);
                if (u && ((MsgBool0)objc_msgSend)(u, sel_registerName("isFileURL"))) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int extract_dropped_files(id info) {
    if (!info) return 0;
    id pb = ((MsgId0)objc_msgSend)(info, sel_registerName("draggingPasteboard"));
    if (!pb) return 0;

    int count = 0;

    // 1. Legacy multi-file Finder list (reliable across macOS versions)
    id t_fn = ns_string("NSFilenamesPboardType");
    if (t_fn) {
        id plist = ((MsgId1)objc_msgSend)(pb, sel_registerName("propertyListForType:"), t_fn);
        if (plist && ((MsgBool1)objc_msgSend)(plist, sel_registerName("respondsToSelector:"),
                (id)sel_registerName("count"))) {
            unsigned long n = ((MsgU64_0)objc_msgSend)(plist, sel_registerName("count"));
            for (unsigned long i = 0; i < n; i++) {
                id item = ((MsgIdU64)objc_msgSend)(plist, sel_registerName("objectAtIndex:"), i);
                if (item && ((MsgBool1)objc_msgSend)(item, sel_registerName("respondsToSelector:"),
                        (id)sel_registerName("UTF8String"))) {
                    const char *utf8 = ((MsgCStr0)objc_msgSend)(item, sel_registerName("UTF8String"));
                    if (utf8 && utf8[0] != '\0') {
                        enqueue_path(utf8);
                        count++;
                    }
                }
            }
        }
    }

    if (count > 0) return count;

    // 2. Modern NSPasteboardTypeFileURL (`public.file-url`) via NSURL readObjectsForClasses:options:
    Class url_cls = objc_getClass("NSURL");
    Class arr_cls = objc_getClass("NSArray");
    if (url_cls && arr_cls) {
        id classes = ((MsgId1)objc_msgSend)((id)arr_cls, sel_registerName("arrayWithObject:"), (id)url_cls);
        id objs = ((MsgId2)objc_msgSend)(pb, sel_registerName("readObjectsForClasses:options:"), classes, nil);
        if (objs) {
            unsigned long n = ((MsgU64_0)objc_msgSend)(objs, sel_registerName("count"));
            for (unsigned long i = 0; i < n; i++) {
                id u = ((MsgIdU64)objc_msgSend)(objs, sel_registerName("objectAtIndex:"), i);
                if (u && ((MsgBool0)objc_msgSend)(u, sel_registerName("isFileURL"))) {
                    id path = ((MsgId0)objc_msgSend)(u, sel_registerName("path"));
                    if (path) {
                        const char *utf8 = ((MsgCStr0)objc_msgSend)(path, sel_registerName("UTF8String"));
                        if (utf8 && utf8[0] != '\0') {
                            enqueue_path(utf8);
                            count++;
                        }
                    }
                }
            }
        }
    }

    if (count > 0) return count;

    // 3. Fallback single stringForType:@"public.file-url"
    id t_url = ns_string("public.file-url");
    if (t_url && url_cls) {
        id url_str = ((MsgId1)objc_msgSend)(pb, sel_registerName("stringForType:"), t_url);
        if (url_str) {
            id u = ((MsgId1)objc_msgSend)((id)url_cls, sel_registerName("URLWithString:"), url_str);
            if (u && ((MsgBool0)objc_msgSend)(u, sel_registerName("isFileURL"))) {
                id path = ((MsgId0)objc_msgSend)(u, sel_registerName("path"));
                if (path) {
                    const char *utf8 = ((MsgCStr0)objc_msgSend)(path, sel_registerName("UTF8String"));
                    if (utf8 && utf8[0] != '\0') {
                        enqueue_path(utf8);
                        count++;
                    }
                }
            }
        }
    }

    return count;
}

static unsigned long drag_entered_impl(id self, SEL _cmd, id info, IMP orig) {
    if (pasteboard_has_file_urls(info)) {
        set_dragging_over(1);
        return NS_DRAG_OP_COPY;
    }
    if (orig) return ((MsgU64_1)orig)(self, _cmd, info);
    return NS_DRAG_OP_NONE;
}

static unsigned long drag_updated_impl(id self, SEL _cmd, id info, IMP orig) {
    if (pasteboard_has_file_urls(info)) {
        set_dragging_over(1);
        return NS_DRAG_OP_COPY;
    }
    if (orig) return ((MsgU64_1)orig)(self, _cmd, info);
    return NS_DRAG_OP_NONE;
}

static void drag_exited_impl(id self, SEL _cmd, id info, IMP orig) {
    set_dragging_over(0);
    if (orig) ((MsgVoid1)orig)(self, _cmd, info);
}

static BOOL prepare_drag_impl(id self, SEL _cmd, id info, IMP orig) {
    if (pasteboard_has_file_urls(info)) return YES;
    if (orig) return ((MsgBool1)orig)(self, _cmd, info);
    return NO;
}

static BOOL perform_drag_impl(id self, SEL _cmd, id info, IMP orig) {
    set_dragging_over(0);
    if (pasteboard_has_file_urls(info)) {
        return extract_dropped_files(info) > 0 ? YES : NO;
    }
    if (orig) return ((MsgBool1)orig)(self, _cmd, info);
    return NO;
}

static void conclude_drag_impl(id self, SEL _cmd, id info, IMP orig) {
    set_dragging_over(0);
    if (orig) ((MsgVoid1)orig)(self, _cmd, info);
}

// NSWindow handlers
static unsigned long win_drag_entered(id self, SEL _cmd, id info) { return drag_entered_impl(self, _cmd, info, g_orig_drag_entered); }
static unsigned long win_drag_updated(id self, SEL _cmd, id info) { return drag_updated_impl(self, _cmd, info, g_orig_drag_updated); }
static void win_drag_exited(id self, SEL _cmd, id info) { drag_exited_impl(self, _cmd, info, g_orig_drag_exited); }
static BOOL win_prepare_drag(id self, SEL _cmd, id info) { return prepare_drag_impl(self, _cmd, info, g_orig_prepare_drag); }
static BOOL win_perform_drag(id self, SEL _cmd, id info) { return perform_drag_impl(self, _cmd, info, g_orig_perform_drag); }
static void win_conclude_drag(id self, SEL _cmd, id info) { conclude_drag_impl(self, _cmd, info, g_orig_conclude_drag); }

// NSView contentView handlers
static unsigned long view_drag_entered(id self, SEL _cmd, id info) { return drag_entered_impl(self, _cmd, info, g_orig_view_drag_entered); }
static unsigned long view_drag_updated(id self, SEL _cmd, id info) { return drag_updated_impl(self, _cmd, info, g_orig_view_drag_updated); }
static void view_drag_exited(id self, SEL _cmd, id info) { drag_exited_impl(self, _cmd, info, g_orig_view_drag_exited); }
static BOOL view_prepare_drag(id self, SEL _cmd, id info) { return prepare_drag_impl(self, _cmd, info, g_orig_view_prepare_drag); }
static BOOL view_perform_drag(id self, SEL _cmd, id info) { return perform_drag_impl(self, _cmd, info, g_orig_view_perform_drag); }
static void view_conclude_drag(id self, SEL _cmd, id info) { conclude_drag_impl(self, _cmd, info, g_orig_view_conclude_drag); }

// Finder "Open With" NSApplicationDelegate hooks
static BOOL delegate_open_file(id self, SEL _cmd, id sender, id filename) {
    if (filename && ((MsgBool1)objc_msgSend)(filename, sel_registerName("respondsToSelector:"),
            (id)sel_registerName("UTF8String"))) {
        const char *utf8 = ((MsgCStr0)objc_msgSend)(filename, sel_registerName("UTF8String"));
        if (utf8 && utf8[0] != '\0') {
            enqueue_path(utf8);
            if (g_orig_open_file) {
                (void)((BOOL (*)(id, SEL, id, id))g_orig_open_file)(self, _cmd, sender, filename);
            }
            return YES;
        }
    }
    if (g_orig_open_file) {
        return ((BOOL (*)(id, SEL, id, id))g_orig_open_file)(self, _cmd, sender, filename);
    }
    return NO;
}

static void delegate_open_files(id self, SEL _cmd, id sender, id filenames) {
    int handled = 0;
    if (filenames && ((MsgBool1)objc_msgSend)(filenames, sel_registerName("respondsToSelector:"),
            (id)sel_registerName("count"))) {
        unsigned long n = ((MsgU64_0)objc_msgSend)(filenames, sel_registerName("count"));
        for (unsigned long i = 0; i < n; i++) {
            id item = ((MsgIdU64)objc_msgSend)(filenames, sel_registerName("objectAtIndex:"), i);
            if (item && ((MsgBool1)objc_msgSend)(item, sel_registerName("respondsToSelector:"),
                    (id)sel_registerName("UTF8String"))) {
                const char *utf8 = ((MsgCStr0)objc_msgSend)(item, sel_registerName("UTF8String"));
                if (utf8 && utf8[0] != '\0') {
                    enqueue_path(utf8);
                    handled++;
                }
            }
        }
    }
    if (g_orig_open_files) {
        ((MsgVoid2)g_orig_open_files)(self, _cmd, sender, filenames);
    } else if (sender && ((MsgBool1)objc_msgSend)(sender, sel_registerName("respondsToSelector:"),
            (id)sel_registerName("replyToOpenOrPrint:"))) {
        // NSApplicationDelegateReplySuccess == 0, NSApplicationDelegateReplyFailure == 2
        ((MsgVoidU64)objc_msgSend)(sender, sel_registerName("replyToOpenOrPrint:"), handled > 0 ? 0UL : 2UL);
    }
}

static void delegate_open_urls(id self, SEL _cmd, id sender, id urls) {
    if (urls && ((MsgBool1)objc_msgSend)(urls, sel_registerName("respondsToSelector:"),
            (id)sel_registerName("count"))) {
        unsigned long n = ((MsgU64_0)objc_msgSend)(urls, sel_registerName("count"));
        for (unsigned long i = 0; i < n; i++) {
            id u = ((MsgIdU64)objc_msgSend)(urls, sel_registerName("objectAtIndex:"), i);
            if (u && ((MsgBool0)objc_msgSend)(u, sel_registerName("isFileURL"))) {
                id path = ((MsgId0)objc_msgSend)(u, sel_registerName("path"));
                if (path) {
                    const char *utf8 = ((MsgCStr0)objc_msgSend)(path, sel_registerName("UTF8String"));
                    if (utf8 && utf8[0] != '\0') enqueue_path(utf8);
                }
            }
        }
    }
    if (g_orig_open_urls) {
        ((MsgVoid2)g_orig_open_urls)(self, _cmd, sender, urls);
    }
}

static IMP install_method(Class cls, const char *sel_name, IMP new_imp, const char *types) {
    SEL sel = sel_registerName(sel_name);
    Method m = class_getInstanceMethod(cls, sel);
    IMP prev = m ? method_getImplementation(m) : NULL;
    if (!class_addMethod(cls, sel, new_imp, types)) {
        (void)method_setImplementation(m, new_imp);
    }
    return prev == new_imp ? NULL : prev;
}

static int window_already_registered(id win) {
    for (size_t i = 0; i < g_registered_win_count; i++) {
        if (g_registered_windows[i] == win) return 1;
    }
    return 0;
}

static void attach_to_window(id win) {
    if (!win) return;
    id types = make_drag_types_array();
    if (!types) return;

    // Hook window class once
    Class wcls = object_getClass(win);
    if (wcls && wcls != g_hooked_win_class && g_hooked_win_class == Nil) {
        g_orig_drag_entered  = install_method(wcls, "draggingEntered:",         (IMP)win_drag_entered, "Q@:@");
        g_orig_drag_updated  = install_method(wcls, "draggingUpdated:",         (IMP)win_drag_updated, "Q@:@");
        g_orig_drag_exited   = install_method(wcls, "draggingExited:",          (IMP)win_drag_exited,  "v@:@");
        g_orig_prepare_drag  = install_method(wcls, "prepareForDragOperation:", (IMP)win_prepare_drag, "B@:@");
        g_orig_perform_drag  = install_method(wcls, "performDragOperation:",    (IMP)win_perform_drag, "B@:@");
        g_orig_conclude_drag = install_method(wcls, "concludeDragOperation:",   (IMP)win_conclude_drag,"v@:@");
        g_hooked_win_class = wcls;
    }

    // Hook contentView class once as well so drops anywhere inside the Metal view fire reliably
    id view = ((MsgId0)objc_msgSend)(win, sel_registerName("contentView"));
    if (view) {
        Class vcls = object_getClass(view);
        if (vcls && vcls != g_hooked_view_class && vcls != g_hooked_win_class && g_hooked_view_class == Nil) {
            g_orig_view_drag_entered  = install_method(vcls, "draggingEntered:",         (IMP)view_drag_entered, "Q@:@");
            g_orig_view_drag_updated  = install_method(vcls, "draggingUpdated:",         (IMP)view_drag_updated, "Q@:@");
            g_orig_view_drag_exited   = install_method(vcls, "draggingExited:",          (IMP)view_drag_exited,  "v@:@");
            g_orig_view_prepare_drag  = install_method(vcls, "prepareForDragOperation:", (IMP)view_prepare_drag, "B@:@");
            g_orig_view_perform_drag  = install_method(vcls, "performDragOperation:",    (IMP)view_perform_drag, "B@:@");
            g_orig_view_conclude_drag = install_method(vcls, "concludeDragOperation:",   (IMP)view_conclude_drag,"v@:@");
            g_hooked_view_class = vcls;
        }
    }

    if (!window_already_registered(win)) {
        ((MsgVoid1)objc_msgSend)(win, sel_registerName("registerForDraggedTypes:"), types);
        if (view) {
            ((MsgVoid1)objc_msgSend)(view, sel_registerName("registerForDraggedTypes:"), types);
        }
        if (g_registered_win_count < 16) {
            g_registered_windows[g_registered_win_count++] = win;
        }
    }
}

static void attach_delegate_if_ready(void) {
    if (!NSApp) return;
    id del = ((MsgId0)objc_msgSend)(NSApp, sel_registerName("delegate"));
    if (!del) return;
    Class dcls = object_getClass(del);
    if (!dcls || dcls == g_hooked_delegate_class) return;
    if (g_hooked_delegate_class == Nil) {
        g_orig_open_file  = install_method(dcls, "application:openFile:",  (IMP)delegate_open_file,  "B@:@@");
        g_orig_open_files = install_method(dcls, "application:openFiles:", (IMP)delegate_open_files, "v@:@@");
        g_orig_open_urls  = install_method(dcls, "application:openURLs:",  (IMP)delegate_open_urls,  "v@:@@");
        g_hooked_delegate_class = dcls;
    }
}

static void attach_if_ready(void) {
    // Only attach when an actual AppKit NSApplication instance already exists (never spin up GUI in CLI tests).
    if (!NSApp) return;
    Class thread_cls = objc_getClass("NSThread");
    if (thread_cls && !((MsgBool0)objc_msgSend)((id)thread_cls, sel_registerName("isMainThread"))) {
        return;
    }

    attach_delegate_if_ready();

    id win = ((MsgId0)objc_msgSend)(NSApp, sel_registerName("mainWindow"));
    if (!win) win = ((MsgId0)objc_msgSend)(NSApp, sel_registerName("keyWindow"));
    if (!win) {
        id wins = ((MsgId0)objc_msgSend)(NSApp, sel_registerName("windows"));
        if (wins && ((MsgU64_0)objc_msgSend)(wins, sel_registerName("count")) > 0) {
            win = ((MsgIdU64)objc_msgSend)(wins, sel_registerName("objectAtIndex:"), 0UL);
        }
    }
    if (win) attach_to_window(win);
}

static void unregister_window(id win) {
    if (!win) return;
    size_t write_idx = 0;
    for (size_t i = 0; i < g_registered_win_count; i++) {
        if (g_registered_windows[i] != win) {
            g_registered_windows[write_idx++] = g_registered_windows[i];
        }
    }
    for (size_t i = write_idx; i < g_registered_win_count; i++) {
        g_registered_windows[i] = nil;
    }
    g_registered_win_count = write_idx;
}

static void observer_handle_notif(id self, SEL _cmd, id notif) {
    (void)self;
    (void)_cmd;
    if (notif) {
        id name = ((MsgId0)objc_msgSend)(notif, sel_registerName("name"));
        id close_name = ns_string("NSWindowWillCloseNotification");
        if (name && close_name && ((MsgBool1)objc_msgSend)(name, sel_registerName("isEqualToString:"), close_name)) {
            id obj = ((MsgId0)objc_msgSend)(notif, sel_registerName("object"));
            unregister_window(obj);
            return;
        }
    }
    attach_if_ready();
}

static void install_notification_observer(void) {
    if (g_observer || !NSApp) return;
    Class nc_cls = objc_getClass("NSNotificationCenter");
    Class obj_cls = objc_getClass("NSObject");
    if (!nc_cls || !obj_cls) return;

    Class obs_cls = objc_getClass("TracerDropObserver");
    if (!obs_cls) {
        obs_cls = objc_allocateClassPair(obj_cls, "TracerDropObserver", 0);
        if (!obs_cls) return;
        class_addMethod(obs_cls, sel_registerName("handleWindowNotif:"), (IMP)observer_handle_notif, "v@:@");
        objc_registerClassPair(obs_cls);
    }

    id obs = ((MsgId0)objc_msgSend)((id)obs_cls, sel_registerName("new"));
    if (!obs) return;
    id nc = ((MsgId0)objc_msgSend)((id)nc_cls, sel_registerName("defaultCenter"));
    if (!nc) {
        ((MsgVoid0)objc_msgSend)(obs, sel_registerName("release"));
        return;
    }

    SEL add_sel = sel_registerName("addObserver:selector:name:object:");
    SEL cb_sel = sel_registerName("handleWindowNotif:");
    id n1 = ns_string("NSWindowDidBecomeMainNotification");
    id n2 = ns_string("NSWindowDidBecomeKeyNotification");
    id n3 = ns_string("NSApplicationDidFinishLaunchingNotification");
    id n4 = ns_string("NSWindowWillCloseNotification");
    if (n1) ((MsgVoid4)objc_msgSend)(nc, add_sel, obs, cb_sel, n1, nil);
    if (n2) ((MsgVoid4)objc_msgSend)(nc, add_sel, obs, cb_sel, n2, nil);
    if (n3) ((MsgVoid4)objc_msgSend)(nc, add_sel, obs, cb_sel, n3, nil);
    if (n4) ((MsgVoid4)objc_msgSend)(nc, add_sel, obs, cb_sel, n4, nil);
    g_observer = obs;
}

static void remove_notification_observer(void) {
    if (!g_observer) return;
    Class nc_cls = objc_getClass("NSNotificationCenter");
    if (nc_cls) {
        id nc = ((MsgId0)objc_msgSend)((id)nc_cls, sel_registerName("defaultCenter"));
        if (nc) ((MsgVoid1)objc_msgSend)(nc, sel_registerName("removeObserver:"), g_observer);
    }
    ((MsgVoid0)objc_msgSend)(g_observer, sel_registerName("release"));
    g_observer = nil;
    g_registered_win_count = 0;
}

#else

static void attach_if_ready(void) {}
static void install_notification_observer(void) {}
static void remove_notification_observer(void) {}

int32_t tracer_drop_reduce_motion(void) {
    return 0;
}

#endif

#ifdef __APPLE__
int32_t tracer_drop_reduce_motion(void) {
    if (!NSApp) return 0;
    Class ws_cls = objc_getClass("NSWorkspace");
    if (!ws_cls) return 0;
    typedef BOOL (*MsgBoolSel)(id, SEL, SEL);
    SEL responds_sel = sel_registerName("respondsToSelector:");
    SEL shared_sel = sel_registerName("sharedWorkspace");
    if (!((MsgBoolSel)objc_msgSend)((id)ws_cls, responds_sel, shared_sel)) {
        return 0;
    }
    id ws = ((MsgId0)objc_msgSend)((id)ws_cls, shared_sel);
    if (!ws) return 0;
    SEL rm_sel = sel_registerName("accessibilityDisplayShouldReduceMotion");
    if (!((MsgBoolSel)objc_msgSend)(ws, responds_sel, rm_sel)) {
        return 0;
    }
    return ((MsgBool0)objc_msgSend)(ws, rm_sel) ? 1 : 0;
}
#endif

int32_t tracer_drop_install(void) {
    pthread_mutex_lock(&g_mu);
    int rfd = ensure_pipe_locked();
    pthread_mutex_unlock(&g_mu);
    if (rfd < 0) return -1;

    install_notification_observer();
    attach_if_ready();
    return (int32_t)rfd;
}

/// Drains wake pipe, lazily attaches if window appeared late, and pops next dropped UTF-8 path.
/// Returns 0 if empty, 1 if copied completely, 2 if truncated (`*out_len` holds full length).
int32_t tracer_drop_poll(uint8_t *out, uint64_t cap, uint64_t *out_len) {
    if (out_len) *out_len = 0;
    drain_pipe();
    attach_if_ready();

    char *path = NULL;
    pthread_mutex_lock(&g_mu);
    if (g_q_count > 0) {
        path = g_queue[g_q_head];
        g_queue[g_q_head] = NULL;
        g_q_head = (g_q_head + 1) % TRACER_DROP_QUEUE_CAP;
        g_q_count--;
    }
    pthread_mutex_unlock(&g_mu);

    if (!path) return 0;
    size_t len = strlen(path);
    if (out_len) *out_len = (uint64_t)len;
    int32_t rc = 1;
    if (out && cap > 0) {
        size_t n = len;
        if (n > (size_t)cap) {
            n = (size_t)cap;
            rc = 2;
        }
        memcpy(out, path, n);
    } else if (len > 0) {
        rc = 2;
    }
    free(path);
    return rc;
}

int32_t tracer_drop_is_dragging_over(void) {
    attach_if_ready();
    return atomic_load(&g_dragging_over) ? 1 : 0;
}

void tracer_drop_shutdown(void) {
    remove_notification_observer();
    atomic_store(&g_dragging_over, 0);

    pthread_mutex_lock(&g_mu);
    clear_queue_locked();
    if (g_pipe[0] >= 0) {
        close(g_pipe[0]);
        g_pipe[0] = -1;
    }
    if (g_pipe[1] >= 0) {
        close(g_pipe[1]);
        g_pipe[1] = -1;
    }
    pthread_mutex_unlock(&g_mu);
}
