// Android build: features that need desktop-only pieces (GEGL helper process, SANE/gphoto2
// scanners, dlopen'ed libheif) are replaced by inert stubs. See docs/NOT-PORTED.md.
#include "formats/heif_document_io.hpp"
#include "ui/gegl_filters.hpp"
#include "ui/main_window.hpp"
#include "ui/scanner_import.hpp"

namespace patchy::heif {
bool host_libheif_available() { return false; }
}  // namespace patchy::heif

namespace patchy::ui {

bool install_xcf_effect_runner() { return false; }

ScannerAcquireResult acquire_image_from_scanner(QWidget* /*parent*/) { return ScannerAcquireResult{}; }

void MainWindow::start_gegl_filter_scan() {}
void MainWindow::ensure_gegl_filters_scanned() {}
void MainWindow::rebuild_gegl_filters_menu() {}
std::shared_ptr<const FilterRegistry> MainWindow::gegl_filter_registry_for(const QString& /*identifier*/) const {
  return nullptr;
}
void MainWindow::add_gegl_filter_credit(const QString& /*identifier*/, FilterDialogSpec& /*spec*/) const {}

}  // namespace patchy::ui
