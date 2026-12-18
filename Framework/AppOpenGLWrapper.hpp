#pragma once

#ifdef USE_GLAD_GLLOADER
#include <glad/glad.h>
#define APP_CALL_GLFUNC
#define initializeOpenGLFunctions gladLoadGL
#else
#include <QtGui/QOpenGLContext>
#include <QtGui/QOpenGLExtraFunctions>

// Qt owns the function table and replaces it along with the widget context.
#define APP_CALL_GLFUNC QOpenGLContext::currentContext()->extraFunctions()->
#endif
