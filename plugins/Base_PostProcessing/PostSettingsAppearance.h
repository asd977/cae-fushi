#pragma once

#include <QPalette>
#include <QWidget>

// The dock frame uses Window (light theme: grey) while the other post editors
// are intended to use the theme's Base canvas. Keep all three application
// palettes authoritative; never assign literal RGB values or style sheets.
namespace PostSettingsAppearance {
inline void apply(QWidget* page)
{
    if (!page) return;
    page->setProperty("postSettingsBaseCanvas", true);
    page->setBackgroundRole(QPalette::Base);
    page->setAutoFillBackground(true);
}
} // namespace PostSettingsAppearance
