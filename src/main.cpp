#include "AppHome.h"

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
    // Dev aid (opt-in builds only): OPENRAVE_GRAB=<file.png> saves the window after it settles, then quits.
    // Lets UI changes be checked without screen-recording permission.
    // OPENRAVE_OPEN=<video> opens it in the player at startup and starts playing, for checking playback the same way.
    if (const QString open = qEnvironmentVariable("OPENRAVE_OPEN"); !open.isEmpty()) {
        const auto roots = engine.rootObjects();
        if (auto *player = roots.isEmpty() ? nullptr : roots.first()->findChild<QObject *>(QStringLiteral("player"))) {
            // After the first frame: mpv's video output needs the player's renderer, made when it is first drawn.
            QTimer::singleShot(500, player, [player, open] { QMetaObject::invokeMethod(player, "load", Q_ARG(QUrl, QUrl::fromLocalFile(open))); });
            QTimer::singleShot(1500, player, [player] { QMetaObject::invokeMethod(player, "setPaused", Q_ARG(bool, false)); });
        }
    }
    if (const QString grab = qEnvironmentVariable("OPENRAVE_GRAB"); !grab.isEmpty()) {
        QTimer::singleShot(3000, &app, [&engine, grab] {
            const auto roots = engine.rootObjects();
            auto *window = roots.isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(roots.first());
            const bool saved = window && window->grabWindow().save(grab);
            QCoreApplication::exit(saved ? 0 : 1);
        });
    }
#endif

    return app.exec();
}
