#include "AppHome.h"
#ifdef OPENRAVE_DEV_OVERRIDES
#include "DevHooks.h"
#endif

#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <clocale>
#include <QTimer>

int main(int argc, char *argv[])
{
    // libmpv renders through OpenGL (MpvPlayer), so the scene graph must use it too, not Metal/D3D/Vulkan.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#ifdef Q_OS_MACOS
    QSurfaceFormat format; // macOS only gives a modern GL as a 3.2+ core profile; the default is legacy 2.1
    format.setVersion(4, 1);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(format);
#endif
    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C"); // libmpv refuses to start otherwise (it parses numbers itself)
    app.setApplicationName("OpenRave");
    app.setWindowIcon(QIcon(QStringLiteral(":/src/icons/app-icon.svg"))); // title bars and taskbars; macOS uses the bundle's .icns

    // The bundled UI font (Theme.fontFamily); without it Qt falls back to the system font.
    for (QDirIterator it(QStringLiteral(":/src/fonts"), {QStringLiteral("*.ttf")}); it.hasNext();) {
        if (QFontDatabase::addApplicationFont(it.next()) < 0)
            qWarning("could not load font %s", qPrintable(it.filePath()));
    }

    // Everything we save lives in ~/.openrave (or $OPENRAVE_HOME): config.ini now, library.db later.
    if (!AppHome::ensure())
        qWarning("could not create %s; settings won't be saved", qPrintable(AppHome::path()));

    QQmlApplicationEngine engine;
    engine.setInitialProperties({{QStringLiteral("configFile"), QUrl::fromLocalFile(AppHome::configFile())}});
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("OpenRave", "Main");

#ifdef OPENRAVE_DEV_OVERRIDES
    DevHooks::run(engine); // opt-in builds only: screenshots and scripted watch parties (DevHooks.h)
#endif

    return app.exec();
}
