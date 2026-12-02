// Settings → Appearance: light or dark at once, the bundled Breeze icons where the system has
// none, the editors' syntax colours following.
#include "Appearance.hpp"
#include "AppTestAccess.hpp"
#include "Support.hpp"

#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>
#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QTest>
#include <catch2/catch_test_macros.hpp>

using A = AppTestAccess;

TEST_CASE("Appearance: dark and light at once, icons and editors follow", "[app][appearance]") {
    // The bundled themes are in the app's resources, with every icon the app asks for.
    CHECK_FALSE(QIcon(QStringLiteral(":/icontheme/zpevnikar-light/actions/22/go-home.svg")).isNull());
    CHECK_FALSE(QIcon(QStringLiteral(":/icontheme/zpevnikar-dark/actions/22/go-home.svg")).isNull());

    appearance::setUp();
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    MainWindow window;
    window.show();
    REQUIRE(A::openSongbook(window, fixture.root()));
    REQUIRE(A::openExistingSong(window, fixture / "songs/chords/Test/Cz.tex"));
    auto* highlighter = A::editor(window)->findChild<KSyntaxHighlighting::SyntaxHighlighter*>();
    REQUIRE(highlighter);

    appearance::apply(appearance::Scheme::Dark);
    QApplication::processEvents();
    CHECK(appearance::isDark());
    CHECK(QIcon::fallbackThemeName() == QStringLiteral("zpevnikar-dark"));
    CHECK(highlighter->theme().name().contains(QStringLiteral("Dark"))); // no restart needed

    appearance::apply(appearance::Scheme::Light);
    QApplication::processEvents();
    CHECK_FALSE(appearance::isDark());
    CHECK(QIcon::fallbackThemeName() == QStringLiteral("zpevnikar-light"));
    CHECK_FALSE(highlighter->theme().name().contains(QStringLiteral("Dark")));
    // An icon the app asks for by name resolves from the bundled theme.
    QIcon::setThemeName(QStringLiteral("zpevnikar-light"));
    CHECK_FALSE(QIcon::fromTheme(QStringLiteral("vcs-push")).isNull());

    appearance::apply(appearance::Scheme::System); // as the other tests expect it
}

// Screenshots as on Windows (Fusion, no icon theme of the system: the bundled icons), light and
// dark: ZUB_SCREENSHOT_DIR=<folder> zub_app_tests "[.screens]".
TEST_CASE("Screenshots of the appearance", "[.screens]") {
    const QString shots = qEnvironmentVariable("ZUB_SCREENSHOT_DIR");
    if (shots.isEmpty())
        SKIP("ZUB_SCREENSHOT_DIR is not set");
    QDir().mkpath(shots);
    QApplication::setStyle(QStringLiteral("Fusion"));
    QIcon::setThemeName(QString()); // no system theme, as on Windows
    appearance::setUp();
    const auto save = [&](QWidget* widget, const QString& name) {
        QTest::qWait(250);
        widget->grab().save(QDir(shots).filePath(name + QStringLiteral(".png")));
    };
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    MainWindow window;
    window.resize(1300, 800);
    window.show();
    REQUIRE(A::openSongbook(window, fixture.root()));
    for (const auto scheme : {appearance::Scheme::Light, appearance::Scheme::Dark}) {
        appearance::apply(scheme);
        const QString tag = scheme == appearance::Scheme::Dark ? QStringLiteral("dark")
                                                               : QStringLiteral("light");
        A::showView(window, ActivityBar::View::Songs);
        save(&window, QStringLiteral("appearance-%1-1-songs").arg(tag));
        REQUIRE(A::openExistingSong(window, fixture / "songs/chords/Test/Cz.tex"));
        A::showView(window, ActivityBar::View::Song);
        save(&window, QStringLiteral("appearance-%1-2-song").arg(tag));
        A::showView(window, ActivityBar::View::Songbooks);
        save(&window, QStringLiteral("appearance-%1-3-songbooks").arg(tag));
    }
    appearance::apply(appearance::Scheme::System);
}
