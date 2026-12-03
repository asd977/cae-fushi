#pragma once

#include <QCoreApplication>
#include <QSurfaceFormat>
#include <QVTKOpenGLNativeWidget.h>

namespace ViewportOpenGL {
inline QSurfaceFormat format()
{
    auto value = QVTKOpenGLNativeWidget::defaultFormat();
    value.setSamples(4);
    value.setDepthBufferSize(24);
    value.setStencilBufferSize(8);
    return value;
}

// Call before QApplication. The UI starts on the viewport so Qt initializes
// OpenGL composition on its first frame; shared contexts cover dock moves.
inline void initializeApplication()
{
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QSurfaceFormat::setDefaultFormat(format());
}
}
