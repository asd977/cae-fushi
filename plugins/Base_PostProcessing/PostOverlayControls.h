#pragma once
#include <QWidget>
class VisualWidgetService;
class PostOverlayControls final : public QWidget {
public:
    explicit PostOverlayControls(VisualWidgetService* service,QWidget* parent=nullptr);
};
