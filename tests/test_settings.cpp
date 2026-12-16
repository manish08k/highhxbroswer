#include <QtTest>
#include <QUrl>
#include <QUrlQuery>
#include <QTemporaryDir>
#include "SettingsManager.h"

class TestSettings : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        Nova::SettingsManager::instance()
            .initialize(m_dir.path() + "/settings.ini");
    }

    void testHomepage() {
        auto& s = Nova::SettingsManager::instance();

        QCOMPARE(s.homepage(),
                 QString("nova://search/"));

        s.setHomepage("https://news.ycombinator.com");

        QCOMPARE(s.homepage(),
                 QString("https://news.ycombinator.com"));

        s.setHomepage("nova://search/");
    }

    void testSearchEngine() {
        auto& s = Nova::SettingsManager::instance();

        s.setDefaultSearchEngine("Nova");
        QCOMPARE(s.defaultSearchEngine(),
                 QString("Nova"));
    }

    void testSearchUrl() {
        auto& s = Nova::SettingsManager::instance();

        s.setDefaultSearchEngine("Nova");

        const QUrl url(s.searchUrl("hello world"));

        QCOMPARE(url.scheme(), QString("nova"));
        QCOMPARE(url.host(), QString("search"));

        QCOMPARE(
            QUrlQuery(url).queryItemValue(
                "q", QUrl::FullyDecoded),
            QString("hello world"));
    }

    void testAllProviders() {
        auto& s = Nova::SettingsManager::instance();

        QCOMPARE(s.availableSearchEngines().size(), 1);

        for (const QString& name :
             s.availableSearchEngines()) {

            s.setDefaultSearchEngine(name);
            QCOMPARE(s.defaultSearchEngine(), name);

            const QUrl url(s.searchUrl("Nova Browser"));

            QVERIFY(url.isValid());
            QCOMPARE(url.scheme(), QString("nova"));
            QCOMPARE(url.host(), QString("search"));

            QCOMPARE(
                QUrlQuery(url).queryItemValue(
                    "q", QUrl::FullyDecoded),
                QString("Nova Browser"));
        }
    }

    void testInvalidProvider() {
        auto& s = Nova::SettingsManager::instance();

        s.setDefaultSearchEngine("Nova");
        s.setDefaultSearchEngine("Invalid Provider");

        QCOMPARE(s.defaultSearchEngine(),
                 QString("Nova"));
    }

    void testQueryEncoding() {
        auto& s = Nova::SettingsManager::instance();

        s.setDefaultSearchEngine("Nova");

        const QString query = "C++ & Qt #1";

        const QUrl url(s.searchUrl(query));

        QCOMPARE(
            QUrlQuery(url).queryItemValue(
                "q", QUrl::FullyDecoded),
            query);
    }

    void testPrivacyFlags() {
        auto& s = Nova::SettingsManager::instance();

        s.setSaveHistory(false);
        QVERIFY(!s.saveHistory());

        s.setSaveHistory(true);
        QVERIFY(s.saveHistory());
    }

    void testCacheSize() {
        auto& s = Nova::SettingsManager::instance();

        s.setMaxCacheSizeMB(256);
        QCOMPARE(s.maxCacheSizeMB(), 256);
    }

private:
    QTemporaryDir m_dir;
};

QTEST_MAIN(TestSettings)
#include "test_settings.moc"
