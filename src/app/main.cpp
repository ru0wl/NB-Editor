#include "Logging.h"
#include "MainWindow.h"

#include <QApplication>
#include <QDebug>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSettings>
#include <QStyleFactory>

namespace {

// Settings of the program before it was called NB Editor are copied once.
void migrateOldSettings()
{
    QSettings current;
    if (current.contains(QStringLiteral("window/geometry")) || current.contains(QStringLiteral("window/dockState"))) return;
    QSettings previous(QStringLiteral("TruckViz"), QStringLiteral("TruckViz C++"));
    const QStringList keys = previous.allKeys();
    for (const QString &key : keys) current.setValue(key, previous.value(key));
    if (!keys.isEmpty()) qInfo().noquote() << QStringLiteral("[NB Editor] copied %1 settings from the previous NB Editor installation").arg(keys.size());
}

} // namespace

int main(int argc, char *argv[])
{
    nbeditor::installLogging();
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("NB Editor"));
    QApplication::setOrganizationName(QStringLiteral("NBEditor"));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    migrateOldSettings();

    const QString initialFile = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    qInfo().noquote() << QStringLiteral("[NB Editor] version 0.4.0, Qt %1, platform %2%3")
        .arg(QString::fromLatin1(qVersion()), QGuiApplication::platformName(),
             nbeditor::verboseLogging() ? QStringLiteral(", verbose log") : QStringLiteral(" (NB_EDITOR_VERBOSE=1 for details)"));
    nbeditor::MainWindow window(initialFile);
    window.show();
    return app.exec();
}
