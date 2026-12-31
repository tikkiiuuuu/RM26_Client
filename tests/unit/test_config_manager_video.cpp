#include "config/ConfigManager.h"
#include "config/ConfigLoader.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class TestConfigManagerVideo : public QObject {
  Q_OBJECT

private slots:
  void configPathEnvironmentOverride() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    const QString configPath = directory.filePath("commander.json");
    QFile configFile(configPath);
    QVERIFY(configFile.open(QIODevice::WriteOnly));
    QCOMPARE(configFile.write("{\"profile\":\"commander\"}"), qint64(23));
    configFile.close();

    const QByteArray previousValue = qgetenv("RM_CONFIG_PATH");
    qputenv("RM_CONFIG_PATH", configPath.toUtf8());
    QString loadedPath;
    const QJsonObject config = ConfigLoader::load("config.json", &loadedPath);
    if (previousValue.isNull()) {
      qunsetenv("RM_CONFIG_PATH");
    } else {
      qputenv("RM_CONFIG_PATH", previousValue);
    }

    QCOMPARE(config.value("profile").toString(), QStringLiteral("commander"));
    QCOMPARE(QFileInfo(loadedPath).absoluteFilePath(),
             QFileInfo(configPath).absoluteFilePath());
  }

  void optionalArModelIsNotAssumed() {
    QCOMPARE(ConfigManager::instance().getARModelPath(), QString());
    QVERIFY(!ConfigManager::instance().getAROverlayEnabled());
  }

  void industrialCameraGridEnvironmentOverride() {
    const QByteArray previousValue = qgetenv("RM_HERO_CAMERA_GRID");

    qputenv("RM_HERO_CAMERA_GRID", "true");
    QVERIFY(ConfigManager::instance().getIndustrialCameraGridEnabled());

    qputenv("RM_HERO_CAMERA_GRID", "0");
    QVERIFY(!ConfigManager::instance().getIndustrialCameraGridEnabled());

    if (previousValue.isNull()) {
      qunsetenv("RM_HERO_CAMERA_GRID");
    } else {
      qputenv("RM_HERO_CAMERA_GRID", previousValue);
    }
  }

  void videoReceiveEnvironmentOverride() {
    const QByteArray previousValue = qgetenv("RM_VIDEO_RECEIVE_ENABLED");

    qputenv("RM_VIDEO_RECEIVE_ENABLED", "0");
    QVERIFY(!ConfigManager::instance().isVideoReceiveEnabled());

    qputenv("RM_VIDEO_RECEIVE_ENABLED", "true");
    QVERIFY(ConfigManager::instance().isVideoReceiveEnabled());

    if (previousValue.isNull()) {
      qunsetenv("RM_VIDEO_RECEIVE_ENABLED");
    } else {
      qputenv("RM_VIDEO_RECEIVE_ENABLED", previousValue);
    }
  }

  void clientRobotIdEnvironmentRange() {
    const QByteArray previousValue = qgetenv("RM_CLIENT_ROBOT_ID");

    qputenv("RM_CLIENT_ROBOT_ID", "105");
    QCOMPARE(ConfigManager::instance().getClientRobotId(), 105);

    qputenv("RM_CLIENT_ROBOT_ID", "8");
    QVERIFY(ConfigManager::instance().getClientRobotId() != 8);

    if (previousValue.isNull()) {
      qunsetenv("RM_CLIENT_ROBOT_ID");
    } else {
      qputenv("RM_CLIENT_ROBOT_ID", previousValue);
    }
  }
};

QTEST_MAIN(TestConfigManagerVideo)
#include "test_config_manager_video.moc"
