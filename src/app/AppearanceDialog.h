#pragma once

#include "../view/Viewport3D.h"

#include <QDialog>

#include <functional>

class QDoubleSpinBox;
class QPushButton;
class QSlider;

namespace nbeditor {

// Colours, widths and opacity of beams, nodes and node markers. Changes are
// reported while the controls move, so the 3D views update live.
class AppearanceDialog final : public QDialog {
public:
    explicit AppearanceDialog(const Viewport3D::Appearance &initial, QWidget *parent = nullptr);

    const Viewport3D::Appearance &appearance() const { return appearance_; }
    std::function<void(const Viewport3D::Appearance &)> onChanged;

private:
    QWidget *buildBeamsTab();
    QWidget *buildNodesTab();
    QWidget *buildMarkersTab();
    QPushButton *colorButton(const QColor &color, const std::function<void(const QColor &)> &assign, const QString &title);
    void changed();
    void reset();
    void refreshControls();

    Viewport3D::Appearance appearance_;
    QSlider *beamOpacity_ = nullptr;
    QSlider *beamWidth_ = nullptr;
    QSlider *nodeSize_ = nullptr;
    QSlider *nodeOpacity_ = nullptr;
    QHash<QString, QPushButton *> beamColorButtons_;
    QHash<QString, QDoubleSpinBox *> beamWidthSpins_;
    QHash<QString, QPushButton *> nodeColorButtons_;
    QHash<QString, QPushButton *> markerColorButtons_;
};

} // namespace nbeditor
