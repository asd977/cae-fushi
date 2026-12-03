#pragma once

class QWidget;
class VisualWidgetService;

// Simple, standalone dialogs for the PostProcessing ribbon output actions.
// The result-data export dialog is implemented in ResultExportDialog.
void showPostViewTemplateDialog(VisualWidgetService* service, QWidget* parent = nullptr);
void showPostImageExportDialog(VisualWidgetService* service, QWidget* parent = nullptr);
