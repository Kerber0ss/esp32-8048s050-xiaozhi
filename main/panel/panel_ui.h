#ifndef PANEL_UI_H
#define PANEL_UI_H

namespace panel {
extern const char kPanelHtml[] asm("_binary_panel_ui_html_gz_start");
extern const char kPanelHtmlEnd[] asm("_binary_panel_ui_html_gz_end");
extern const char kPanelBootstrap[] asm("_binary_panel_bootstrap_html_gz_start");
extern const char kPanelBootstrapEnd[] asm("_binary_panel_bootstrap_html_gz_end");
}  // namespace panel

#endif  // PANEL_UI_H
