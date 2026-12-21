#include "AppHome.h"

#include <QDirIterator>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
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
