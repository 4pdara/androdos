// SPDX-License-Identifier: Apache-2.0
// Included first (-include) by the original GL JNI units of the app GL layer
// (app_gl.h): the headers they use are declared here, then every EGL and
// GLES function name becomes its slot of androdos_app_gl
// (app_gl_rename.inc, generated with app_gl_names.inc), so each call the
// generated JNI code makes goes through the app GL layer.
#pragma once
#include "app_gl.h"
// The generated getters take glGetBooleanv, glGetFloatv and glGetIntegerv as
// template arguments (functions): windows-app-gl-jni.patch names these
// functions instead, which call through the slots.
#define ANDRODOS_APP_GL_GETTER(name) androdos_app_gl_getter_##name
inline void androdos_app_gl_getter_glGetBooleanv(GLenum pname,GLboolean* data){androdos_app_gl.glGetBooleanv(pname,data);}
inline void androdos_app_gl_getter_glGetFloatv(GLenum pname,GLfloat* data){androdos_app_gl.glGetFloatv(pname,data);}
inline void androdos_app_gl_getter_glGetIntegerv(GLenum pname,GLint* data){androdos_app_gl.glGetIntegerv(pname,data);}
#include "app_gl_rename.inc"
