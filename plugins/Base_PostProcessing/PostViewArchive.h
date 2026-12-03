#pragma once
#include <QWidget>
class VisualWidgetService;
// Reusable controls for view bookmarks, PNG capture and display-style templates.
class PostViewArchive final : public QWidget {
public:
    explicit PostViewArchive(VisualWidgetService* service,QWidget* parent=nullptr);
};
