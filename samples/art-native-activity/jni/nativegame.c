// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A game written wholly in native code (scripts/native-activity-windows-tests.py
// drives it): the NDK's own native_app_glue runs android_main on its thread,
// EGL and OpenGL ES 2 draw into the activity's window. The app checks what it
// can by itself and appends name=ok (or what it saw) to files/game.txt; colours:
//   blue above, black below  waiting for a touch
//   green                    touched
//   red                      a key came
//   white                    after the activity was made again with its state
// Back (Escape) is handled the first time; the letter R makes the activity
// again, the letter Q ends it with ANativeActivity_finish.
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/configuration.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/sensor.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOOPER_ID_OWN (LOOPER_ID_USER)
#define LOOPER_ID_SENSORS (LOOPER_ID_USER + 1)
#define STATE_MAGIC 0x4e475354

struct state { int magic, colour, touches; };
struct game {
    struct android_app* app;
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    int width, height, frames, focus, downs, moves, keys, backs;
    float down_x, down_y;
    struct state state;
};

static char report_path[512];
static int main_pipe[2] = {-1, -1};   // to the main thread, over its ALooper
static ANativeActivity* main_activity;

static void say(const char* name, const char* format, ...) {
    FILE* file = fopen(report_path, "a");
    if (!file) return;
    fprintf(file, "%s=", name);
    va_list args;
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fputc('\n', file);
    fclose(file);
}
#define CHECK(name, condition, format, ...) \
    do { if (condition) say(name, "ok"); else say(name, format, __VA_ARGS__); } while (0)

// The main thread's work, asked for by a byte in main_pipe.
static int on_main(int fd, int events, void* data) {
    char command = 0;
    (void)data;
    if (!(events & ALOOPER_EVENT_INPUT) || read(fd, &command, 1) != 1) return 1;
    JNIEnv* env = main_activity->env;
    jclass type = (*env)->GetObjectClass(env, main_activity->clazz);
    if (command == 'R') {
        (*env)->CallVoidMethod(env, main_activity->clazz, (*env)->GetMethodID(env, type, "recreate", "()V"));
    } else if (command == 'F') {
        // The flags ANativeActivity_setWindowFlags asked for (posted before this).
        jobject window = (*env)->CallObjectMethod(env, main_activity->clazz, (*env)->GetMethodID(env, type, "getWindow", "()Landroid/view/Window;"));
        jclass window_type = (*env)->GetObjectClass(env, window);
        jobject attributes = (*env)->CallObjectMethod(env, window, (*env)->GetMethodID(env, window_type, "getAttributes", "()Landroid/view/WindowManager$LayoutParams;"));
        jclass attributes_type = (*env)->GetObjectClass(env, attributes);
        const int flags = (*env)->GetIntField(env, attributes, (*env)->GetFieldID(env, attributes_type, "flags", "I"));
        const int format = (*env)->GetIntField(env, attributes, (*env)->GetFieldID(env, attributes_type, "format", "I"));
        CHECK("window_flags", (flags & AWINDOW_FLAG_KEEP_SCREEN_ON) && format == WINDOW_FORMAT_RGBA_8888, "flags %x format %d", flags, format);
        (*env)->DeleteLocalRef(env, window_type);
        (*env)->DeleteLocalRef(env, attributes_type);
        (*env)->DeleteLocalRef(env, attributes);
        (*env)->DeleteLocalRef(env, window);
    }
    (*env)->DeleteLocalRef(env, type);
    return 1;
}

// The entry point the manifest names, on the main thread.
void nativegame_onCreate(ANativeActivity* activity, void* saved, size_t size) {
    snprintf(report_path, sizeof(report_path), "%s/game.txt", activity->internalDataPath);
    main_activity = activity;
    ALooper* looper = ALooper_forThread();
    if (main_pipe[0] < 0) {
        const int made = looper && pipe(main_pipe) == 0 && ALooper_addFd(looper, main_pipe[0], 0, ALOOPER_EVENT_INPUT, on_main, NULL) == 1;
        CHECK("main_looper", made, "%p", (void*)looper);
    }
    ANativeActivity_onCreate(activity, saved, size);
}

static void check_activity(struct android_app* app) {
    ANativeActivity* activity = app->activity;
    CHECK("activity", activity->sdkVersion >= 26 && activity->vm && activity->env && activity->clazz && activity->callbacks &&
          activity == main_activity, "sdk %d", activity->sdkVersion);
    CHECK("paths", strstr(activity->internalDataPath, "com.androdos.nativegame") && activity->externalDataPath && activity->obbPath,
          "%s", activity->internalDataPath);
    char text[64] = "";
    AAsset* asset = AAssetManager_open(activity->assetManager, "greeting.txt", AASSET_MODE_BUFFER);
    const int length = asset ? AAsset_read(asset, text, sizeof(text) - 1) : -1;
    if (asset) AAsset_close(asset);
    CHECK("assets", length > 0 && !strcmp(text, "\u05e9\u05dc\u05d5\u05dd \u05de\u05d4\u05e7\u05d5\u05d3 \u05d4\u05de\u05e7\u05d5\u05de\u05d9\n"), "%d %s", length, text);
    // Java from this thread, through the activity's JavaVM.
    JNIEnv* env = NULL;
    char package[128] = "";
    if ((*activity->vm)->AttachCurrentThread(activity->vm, &env, NULL) == JNI_OK) {
        jclass type = (*env)->GetObjectClass(env, activity->clazz);
        jstring name = (*env)->CallObjectMethod(env, activity->clazz, (*env)->GetMethodID(env, type, "getPackageName", "()Ljava/lang/String;"));
        const char* chars = (*env)->GetStringUTFChars(env, name, NULL);
        snprintf(package, sizeof(package), "%s", chars);
        (*env)->ReleaseStringUTFChars(env, name, chars);
        (*activity->vm)->DetachCurrentThread(activity->vm);
    }
    CHECK("java", !strcmp(package, "com.androdos.nativegame"), "%s", package);
    // The configuration the glue read from the AssetManager, and one of the app's own.
    AConfiguration* config = app->config;
    char language[3] = "";
    AConfiguration_getLanguage(config, language);
    AConfiguration* own = AConfiguration_new();
    const int differs = AConfiguration_diff(own, config);
    AConfiguration_copy(own, config);
    AConfiguration_setOrientation(own, ACONFIGURATION_ORIENTATION_SQUARE);
    CHECK("configuration", (!strcmp(language, "iw") || !strcmp(language, "he")) && AConfiguration_getDensity(config) >= 120 &&
          AConfiguration_getSdkVersion(config) >= 26 && AConfiguration_getScreenWidthDp(config) > 0 && AConfiguration_getScreenHeightDp(config) > 0 &&
          AConfiguration_getSmallestScreenWidthDp(config) > 0 && AConfiguration_getOrientation(config) != ACONFIGURATION_ORIENTATION_ANY &&
          AConfiguration_getLayoutDirection(config) == ACONFIGURATION_LAYOUTDIR_RTL && (differs & ACONFIGURATION_LOCALE) &&
          AConfiguration_diff(own, config) == ACONFIGURATION_ORIENTATION,
          "language %s density %d sdk %d dp %dx%d/%d orientation %d direction %d diff %x", language, AConfiguration_getDensity(config),
          AConfiguration_getSdkVersion(config), AConfiguration_getScreenWidthDp(config), AConfiguration_getScreenHeightDp(config),
          AConfiguration_getSmallestScreenWidthDp(config), AConfiguration_getOrientation(config), AConfiguration_getLayoutDirection(config), differs);
    AConfiguration_delete(own);
    // A PC has no sensors: the lists are empty and the queue stays silent.
    ASensorManager* sensors = ASensorManager_getInstanceForPackage("com.androdos.nativegame");
    ASensorList list = NULL;
    ASensorEvent event;
    const int count = ASensorManager_getSensorList(sensors, &list);
    const ASensor* accelerometer = ASensorManager_getDefaultSensor(sensors, ASENSOR_TYPE_ACCELEROMETER);
    ASensorEventQueue* queue = ASensorManager_createEventQueue(sensors, app->looper, LOOPER_ID_SENSORS, NULL, NULL);
    CHECK("sensors", sensors && count == 0 && list && !accelerometer && queue && ASensorEventQueue_hasEvents(queue) == 0 &&
          ASensorEventQueue_getEvents(queue, &event, 1) <= 0 && ASensorEventQueue_enableSensor(queue, accelerometer) < 0 &&
          ASensor_getType(accelerometer) == ASENSOR_TYPE_INVALID && isnan(ASensor_getResolution(accelerometer)) &&
          ASensorManager_destroyEventQueue(sensors, queue) == 0, "count %d queue %p", count, (void*)queue);
    // A descriptor of the app's own in its Looper, by identifier.
    int own_pipe[2] = {-1, -1}, fd = -1, events = 0, ident = 0;
    void* data = NULL;
    if (pipe(own_pipe) == 0 && ALooper_addFd(app->looper, own_pipe[0], LOOPER_ID_OWN, ALOOPER_EVENT_INPUT, NULL, own_pipe) == 1 &&
        write(own_pipe[1], "x", 1) == 1)
        for (int i = 0; i < 50 && ident != LOOPER_ID_OWN; ++i) {
            ident = ALooper_pollOnce(100, &fd, &events, &data);
            if (ident == LOOPER_ID_MAIN || ident == LOOPER_ID_INPUT) ((struct android_poll_source*)data)->process(app, data);
        }
    CHECK("looper", ident == LOOPER_ID_OWN && fd == own_pipe[0] && events == ALOOPER_EVENT_INPUT && data == own_pipe &&
          ALooper_removeFd(app->looper, own_pipe[0]) == 1, "ident %d fd %d events %d", ident, fd, events);
    close(own_pipe[0]);
    close(own_pipe[1]);
}

static void close_window(struct game* game) {
    if (game->display == EGL_NO_DISPLAY) return;
    eglMakeCurrent(game->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (game->context != EGL_NO_CONTEXT) eglDestroyContext(game->display, game->context);
    if (game->surface != EGL_NO_SURFACE) eglDestroySurface(game->display, game->surface);
    eglTerminate(game->display);
    game->display = EGL_NO_DISPLAY;
    game->context = EGL_NO_CONTEXT;
    game->surface = EGL_NO_SURFACE;
}

static int open_window(struct game* game) {
    const EGLint wanted[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                             EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    const EGLint context[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLConfig config;
    EGLint count = 0, format = 0;
    game->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(game->display, NULL, NULL) || !eglChooseConfig(game->display, wanted, &config, 1, &count) || count < 1 ||
        !eglGetConfigAttrib(game->display, config, EGL_NATIVE_VISUAL_ID, &format))
        return 0;
    // As native games do: the window's buffers take the config's format.
    if (ANativeWindow_setBuffersGeometry(game->app->window, 0, 0, format)) return 0;
    game->surface = eglCreateWindowSurface(game->display, config, game->app->window, NULL);
    game->context = eglCreateContext(game->display, config, EGL_NO_CONTEXT, context);
    if (game->surface == EGL_NO_SURFACE || game->context == EGL_NO_CONTEXT || !eglMakeCurrent(game->display, game->surface, game->surface, game->context)) return 0;
    eglQuerySurface(game->display, game->surface, EGL_WIDTH, &game->width);
    eglQuerySurface(game->display, game->surface, EGL_HEIGHT, &game->height);
    return 1;
}

static void draw(struct game* game) {
    static const float colours[][3] = {{0, 0, 1}, {0, 1, 0}, {1, 0, 0}, {1, 1, 1}};
    if (game->surface == EGL_NO_SURFACE) return;
    eglQuerySurface(game->display, game->surface, EGL_WIDTH, &game->width);
    eglQuerySurface(game->display, game->surface, EGL_HEIGHT, &game->height);
    glViewport(0, 0, game->width, game->height);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, game->height / 2, game->width, game->height - game->height / 2);
    const float* c = colours[game->state.colour & 3];
    glClearColor(c[0], c[1], c[2], 1);
    glClear(GL_COLOR_BUFFER_BIT);
    const GLenum error = glGetError();
    const EGLBoolean swapped = eglSwapBuffers(game->display, game->surface);
    if (game->frames++ == 0) {
        CHECK("gl", swapped && error == GL_NO_ERROR, "swap %d error %x egl %x", swapped, error, eglGetError());
        ANativeActivity_setWindowFlags(game->app->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
        ANativeActivity_setWindowFormat(game->app->activity, WINDOW_FORMAT_RGBA_8888);
    } else if (game->frames == 5 && !game->app->savedState && write(main_pipe[1], "F", 1) != 1) {
        say("window_flags", "pipe %d", errno);  // asked for a few frames after the requests above
    }
}

static void on_command(struct android_app* app, int32_t command) {
    struct game* game = app->userData;
    switch (command) {
    case APP_CMD_INIT_WINDOW: {
        const int open = app->window && open_window(game);
        CHECK("window", open && ANativeWindow_getWidth(app->window) == game->width && ANativeWindow_getHeight(app->window) == game->height &&
              game->width > 0 && game->height > 0, "open %d egl %x size %dx%d", open, eglGetError(), game->width, game->height);
        draw(game);
        break;
    }
    case APP_CMD_TERM_WINDOW:
        close_window(game);
        say("window_closed", "ok");
        break;
    case APP_CMD_GAINED_FOCUS: game->focus = 1; say("focus", "ok"); break;
    case APP_CMD_LOST_FOCUS: game->focus = 0; break;
    case APP_CMD_WINDOW_RESIZED: case APP_CMD_WINDOW_REDRAW_NEEDED: case APP_CMD_CONFIG_CHANGED: draw(game); break;
    case APP_CMD_RESUME: say("resumed", "ok"); break;
    case APP_CMD_SAVE_STATE:
        app->savedState = malloc(sizeof(struct state));
        memcpy(app->savedState, &game->state, sizeof(struct state));
        app->savedStateSize = sizeof(struct state);
        say("state_saved", "ok");
        break;
    default: break;
    }
}

static int32_t on_input(struct android_app* app, AInputEvent* event) {
    struct game* game = app->userData;
    if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION) {
        if (!(AInputEvent_getSource(event) & AINPUT_SOURCE_CLASS_POINTER)) return 0;
        const int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        const float x = AMotionEvent_getX(event, 0), y = AMotionEvent_getY(event, 0);
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            ++game->downs;
            game->down_x = x;
            game->down_y = y;
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            ++game->moves;
        } else if (action == AMOTION_EVENT_ACTION_UP) {
            CHECK("touch", game->downs == 1 && fabsf(x - game->down_x) < 2 && AMotionEvent_getPointerCount(event) == 1 && AMotionEvent_getPointerId(event, 0) == 0 &&
                  AMotionEvent_getRawX(event, 0) == x && AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0) == y &&
                  AMotionEvent_getEventTime(event) >= AMotionEvent_getDownTime(event) && AMotionEvent_getDownTime(event) > 0 &&
                  x > 0 && x < (float)game->width && y > 0 && y < (float)game->height,
                  "downs %d at %.1f,%.1f up %.1f,%.1f raw %.1f pointers %d", game->downs, game->down_x, game->down_y, x, y,
                  AMotionEvent_getRawX(event, 0), (int)AMotionEvent_getPointerCount(event));
            say("touch_at", "%.0f,%.0f of %dx%d", x, y, game->width, game->height);
            ++game->state.touches;
            game->state.colour = 1;
            draw(game);
        }
        return 1;
    }
    const int32_t code = AKeyEvent_getKeyCode(event), action = AKeyEvent_getAction(event);
    if (code == AKEYCODE_BACK) {
        // Handled here the first time, so the activity stays; later left to Android.
        if (action == AKEY_EVENT_ACTION_UP && ++game->backs == 1) say("back", "ok");
        return game->backs <= 1;
    }
    if (action != AKEY_EVENT_ACTION_DOWN) return code >= AKEYCODE_A && code <= AKEYCODE_Z;
    if (code == AKEYCODE_A) {
        CHECK("key", AKeyEvent_getRepeatCount(event) == 0 && AKeyEvent_getDownTime(event) > 0 && AKeyEvent_getEventTime(event) == AKeyEvent_getDownTime(event),
              "repeat %d down %lld", AKeyEvent_getRepeatCount(event), (long long)AKeyEvent_getDownTime(event));
        game->state.colour = 2;
        draw(game);
    } else if (code == AKEYCODE_R) {
        if (write(main_pipe[1], "R", 1) != 1) say("state", "pipe %d", errno);
    } else if (code == AKEYCODE_Q) {
        say("finish", "asked");
        ANativeActivity_finish(app->activity);
    }
    return code >= AKEYCODE_A && code <= AKEYCODE_Z;
}

void android_main(struct android_app* app) {
    struct game game = {.app = app, .display = EGL_NO_DISPLAY, .surface = EGL_NO_SURFACE, .context = EGL_NO_CONTEXT, .state = {STATE_MAGIC, 0, 0}};
    app->userData = &game;
    app->onAppCmd = on_command;
    app->onInputEvent = on_input;
    if (app->savedState) {
        const struct state* saved = app->savedState;
        CHECK("state", app->savedStateSize == sizeof(*saved) && saved->magic == STATE_MAGIC && saved->touches == 1 && saved->colour == 2,
              "size %zu magic %x touches %d colour %d", app->savedStateSize, saved->magic, saved->touches, saved->colour);
        game.state = *saved;
        game.state.colour = 3;
    } else {
        check_activity(app);
    }
    say("running", "%d", app->savedState != NULL);
    while (!app->destroyRequested) {
        struct android_poll_source* source = NULL;
        // A frame every 100 ms, as a game's loop with nothing moving.
        const int ident = ALooper_pollOnce(100, NULL, NULL, (void**)&source);
        if (ident >= 0 && source) source->process(app, source);
        else if (ident == ALOOPER_POLL_TIMEOUT) draw(&game);
    }
    close_window(&game);
    say("destroyed", "%d frames", game.frames);
}
