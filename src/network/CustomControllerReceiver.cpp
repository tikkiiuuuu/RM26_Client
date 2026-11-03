// SPDX-License-Identifier: MIT
/**
 * @file CustomControllerReceiver.cpp
 * @brief 自定义控制器接收器实现
 * @author Clear
 * @date 2026-09-25
 * @copyright Copyright (c) 2026 Fudan University EGA Team (复旦大学星云 EGA 机器人战队).
 */

#include "CustomControllerReceiver.h"

#include <QDateTime>
#include <QDebug>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTimer>
#include <QUdpSocket>

namespace RM {

CustomControllerReceiver::CustomControllerReceiver(QObject *parent)
    : QObject(parent) {
  qRegisterMetaType<CustomControllerState>("RM::CustomControllerState");

  // 串口是默认传输形态：控制器经 RS232-USB 转换器接到主机虚拟串口。
  m_serial = new QSerialPort(this);
  connect(m_serial, &QSerialPort::readyRead, this,
          &CustomControllerReceiver::onSerialReadyRead);
  connect(m_serial, &QSerialPort::errorOccurred, this,
          &CustomControllerReceiver::onSerialError);

  // UDP 路径保留，用于旧 RJ45 链路或无硬件时的工具联调。
  m_socket = new QUdpSocket(this);
  connect(m_socket, &QUdpSocket::readyRead, this,
          &CustomControllerReceiver::onUdpReadyRead);

  m_watchdogTimer = new QTimer(this);
  m_watchdogTimer->setInterval(100);
  connect(m_watchdogTimer, &QTimer::timeout, this,
          &CustomControllerReceiver::onWatchdogTimeout);
}

CustomControllerReceiver::~CustomControllerReceiver() { stop(); }

bool CustomControllerReceiver::startSerial(const QString &portName,
                                           int baudRate) {
  stop();

  const QString trimmedPort = portName.trimmed();
  if (trimmedPort.isEmpty()) {
    reportError(QStringLiteral("自定义控制器串口未配置：请设置 controller.serial_port "
                               "或环境变量 RM_CONTROLLER_SERIAL"));
    return false;
  }

  m_serial->setPortName(trimmedPort);
  m_serial->setBaudRate(baudRate);
  m_serial->setDataBits(QSerialPort::Data8);
  m_serial->setParity(QSerialPort::NoParity);
  m_serial->setStopBits(QSerialPort::OneStop);
  m_serial->setFlowControl(QSerialPort::NoFlowControl);

  // 打开过程中的失败由 startSerial 统一报告，避免 errorOccurred 重复触发。
  m_openingSerial = true;
  const bool opened = m_serial->open(QIODevice::ReadWrite);
  m_openingSerial = false;

  if (!opened) {
    reportError(QStringLiteral("自定义控制器串口 %1 打开失败: %2")
                    .arg(trimmedPort)
                    .arg(m_serial->errorString()));
    return false;
  }

  // 控制器上行速率约 30 Hz、每帧 39 字节，数据量很小；清空历史残留即可。
  m_serial->clear(QSerialPort::AllDirections);

  m_transport = Transport::Serial;
  m_serialPortName = trimmedPort;
  m_watchdogTimer->start();

  qInfo().noquote() << QStringLiteral(
                           "[controller-link] listening serial port=%1 baud=%2 "
                           "(0x0302 over RS232-USB)")
                           .arg(trimmedPort)
                           .arg(baudRate);
  emit listeningChanged(true);
  return true;
}

QStringList CustomControllerReceiver::availableSerialPorts() {
  QStringList result;
  const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
  result.reserve(ports.size());
  for (const QSerialPortInfo &info : ports) {
    QString entry = info.portName();
    const QString description = info.description().trimmed();
    if (!description.isEmpty()) {
      entry += QStringLiteral(" (%1)").arg(description);
    }
    result.append(entry);
  }
  return result;
}

bool CustomControllerReceiver::startSerialAuto(int baudRate) {
  const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
  if (ports.isEmpty()) {
    reportError(QStringLiteral(
        "未发现任何串口：请确认 RS232-USB 转换器已插好、驱动已安装，"
        "并在 controller.serial_port 指定设备名。"));
    return false;
  }

  // 控制器用的转换器常见厂商。命中优先，避免在多串口主机上抢到调试口。
  static const QStringList kPreferredVendors = {
      QStringLiteral("FTDI"),        QStringLiteral("Silicon Labs"),
      QStringLiteral("WCH"),         QStringLiteral("Prolific"),
      QStringLiteral("QinHeng"),     QStringLiteral("1a86"),
      QStringLiteral("0403"),        QStringLiteral("10c4"),
  };

  auto matchesVendor = [](const QSerialPortInfo &info) {
    const QString vendorId = info.hasVendorIdentifier()
                                 ? QString::number(info.vendorIdentifier(), 16)
                                 : QString();
    const QString haystack =
        (info.description() + QLatin1Char(' ') + info.manufacturer() +
         QLatin1Char(' ') + vendorId)
            .toLower();
    for (const QString &vendor : kPreferredVendors) {
      if (haystack.contains(vendor.toLower())) {
        return true;
      }
    }
    return false;
  };

  QStringList candidates;
  for (const QSerialPortInfo &info : ports) {
    if (matchesVendor(info)) {
      candidates.prepend(info.portName());
    } else {
      candidates.append(info.portName());
    }
  }

  QStringList failures;
  // 逐一试探时抑制逐条错误，避免多串口主机（如 /dev/ttyS0..S31）刷屏；
  // 全部失败后只上报一条带完整诊断的信息。
  m_suppressErrors = true;
  for (const QString &candidate : candidates) {
    if (startSerial(candidate, baudRate)) {
      m_suppressErrors = false;
      qInfo().noquote()
          << QStringLiteral("[controller-link] 自动选择串口 %1（候选：%2）")
                 .arg(candidate, availableSerialPorts().join(QStringLiteral("; ")));
      return true;
    }
    failures.append(candidate);
  }
  m_suppressErrors = false;

  reportError(QStringLiteral("所有 %1 个串口均无法打开（%2）：%3。常见原因是当前用户不在 "
                             "dialout 组、设备被其他程序占用，或未接 RS232-USB 转换器。")
                  .arg(failures.size())
                  .arg(failures.join(QStringLiteral(", ")))
                  .arg(m_lastError));
  return false;
}

bool CustomControllerReceiver::startUdp(quint16 port,
                                        const QHostAddress &bindAddress) {
  stop();

  // 与 VideoReceiver 一致：允许快速重启或与诊断工具临时共享端口。
  const bool bound =
      m_socket->bind(bindAddress, port,
                     QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
  if (!bound) {
    reportError(QStringLiteral("自定义控制器 UDP 端口 %1 绑定失败: %2")
                    .arg(port)
                    .arg(m_socket->errorString()));
    return false;
  }

  m_transport = Transport::Udp;
  m_watchdogTimer->start();
  m_boundPort = port;
  qInfo().noquote()
      << QStringLiteral(
             "[controller-link] listening udp port=%1 (0x0302, 兼容 RJ45 链路)")
             .arg(m_boundPort);
  emit listeningChanged(true);
  return true;
}

void CustomControllerReceiver::stop() {
  if (m_watchdogTimer) {
    m_watchdogTimer->stop();
  }

  bool wasActive = false;
  if (m_serial && m_serial->isOpen()) {
    m_serial->close();
    wasActive = true;
  }
  if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
    m_socket->close();
    wasActive = true;
  }

  m_boundPort = 0;
  m_serialPortName.clear();
  if (wasActive) {
    emit listeningChanged(false);
  }

  updateLinkAlive(false, QStringLiteral("接收器已停止"));
}

bool CustomControllerReceiver::isListening() const {
  if (m_transport == Transport::Serial) {
    return m_serial && m_serial->isOpen();
  }
  return m_socket && m_socket->state() == QAbstractSocket::BoundState;
}

QString CustomControllerReceiver::endpointDescription() const {
  if (m_transport == Transport::Serial) {
    return m_serialPortName;
  }
  const quint16 bound = port();
  return bound == 0 ? QStringLiteral("udp:0") : QStringLiteral("udp:%1").arg(bound);
}

quint16 CustomControllerReceiver::port() const {
  if (!m_socket) {
    return 0;
  }
  const quint16 bound = m_socket->localPort();
  return bound != 0 ? bound : m_boundPort;
}

qint64 CustomControllerReceiver::lastFrameAgeMs() const {
  if (m_lastFrameMs < 0) {
    return -1;
  }
  return QDateTime::currentMSecsSinceEpoch() - m_lastFrameMs;
}

void CustomControllerReceiver::setLinkTimeoutMs(int ms) {
  m_linkTimeoutMs = ms < 1 ? 1 : ms;
}

void CustomControllerReceiver::processBytes(const QByteArray &bytes) {
  if (bytes.isEmpty()) {
    return;
  }

  m_totalBytes += static_cast<quint64>(bytes.size());
  const QVector<CustomControllerFrame> frames = m_policy.feed(bytes);
  if (frames.isEmpty()) {
    return;
  }

  m_lastFrameMs = QDateTime::currentMSecsSinceEpoch();
  handleFrames(frames);
  updateLinkAlive(true, QString());
}

void CustomControllerReceiver::onSerialReadyRead() {
  const QByteArray chunk = m_serial->readAll();
  if (chunk.isEmpty()) {
    return;
  }
  ++m_totalDatagrams;
  processBytes(chunk);
}

void CustomControllerReceiver::onSerialError() {
  if (!m_serial) {
    return;
  }
  const QSerialPort::SerialPortError error = m_serial->error();
  if (error == QSerialPort::NoError) {
    return;
  }
  // 打开阶段的失败由 startSerial 报告，这里跳过以免重复。
  if (m_openingSerial) {
    return;
  }
  // 设备热插拔（USB 转换器被拔出）时 Qt 会报 ResourceError/DeviceNotFoundError。
  reportError(QStringLiteral("自定义控制器串口错误(%1): %2")
                  .arg(static_cast<int>(error))
                  .arg(m_serial->errorString()));
  if (error == QSerialPort::ResourceError ||
      error == QSerialPort::DeviceNotFoundError ||
      error == QSerialPort::PermissionError) {
    stop();
  }
}

void CustomControllerReceiver::onUdpReadyRead() {
  while (m_socket && m_socket->hasPendingDatagrams()) {
    QByteArray datagram;
    datagram.resize(static_cast<int>(m_socket->pendingDatagramSize()));
    m_socket->readDatagram(datagram.data(), datagram.size());
    ++m_totalDatagrams;
    processBytes(datagram);
  }
}

void CustomControllerReceiver::onWatchdogTimeout() {
  // 即使从未收到过有效帧，也要周期性输出接收统计：
  // "0 字节" 和 "有字节但组不出帧" 是两类完全不同的故障，现场必须能区分。
  reportReceiveStats();

  if (!m_linkAlive || m_lastFrameMs < 0) {
    return;
  }
  const qint64 ageMs = QDateTime::currentMSecsSinceEpoch() - m_lastFrameMs;
  if (ageMs > m_linkTimeoutMs) {
    updateLinkAlive(false,
                    QStringLiteral("超过 %1 ms 未收到控制器帧").arg(m_linkTimeoutMs));
  }
}

void CustomControllerReceiver::reportReceiveStats() {
  const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
  if (m_lastStatsLogMs >= 0 && nowMs - m_lastStatsLogMs < kStatsLogIntervalMs) {
    return;
  }
  m_lastStatsLogMs = nowMs;

  // 端口打开着但一个字节都没收到：接线、转换器供电或 TX/RX 反接。
  if (m_totalBytes == 0) {
    qWarning().noquote()
        << QStringLiteral("[controller-link] 已打开 %1 但未收到任何字节"
                          "（检查 TX/RX 是否交叉、转换器是否供电、控制器是否在运行）")
               .arg(endpointDescription());
    return;
  }

  // 收到字节但组不出帧：波特率不符或电平异常，最常见。
  if (m_totalFrames == 0) {
    qWarning().noquote()
        << QStringLiteral(
               "[controller-link] 收到 %1 字节但未组出任何有效帧"
               "（crc8=%2 crc16=%3 resync=%4）——优先核对波特率是否为 %5，"
               "以及控制器固件是否为真实数据模式")
               .arg(m_totalBytes)
               .arg(m_policy.crc8Failures())
               .arg(m_policy.crc16Failures())
               .arg(m_policy.resyncBytes())
               .arg(m_serial && m_serial->isOpen() ? m_serial->baudRate() : 0);
    return;
  }

  qInfo().noquote()
      << QStringLiteral(
             "[controller-link] stats bytes=%1 frames=%2 control=%3 lost=%4 "
             "crc8=%5 crc16=%6 resync=%7")
             .arg(m_totalBytes)
             .arg(m_totalFrames)
             .arg(m_controlFrames)
             .arg(m_policy.lostFrames())
             .arg(m_policy.crc8Failures())
             .arg(m_policy.crc16Failures())
             .arg(m_policy.resyncBytes());
}

void CustomControllerReceiver::handleFrames(
    const QVector<CustomControllerFrame> &frames) {
  for (const CustomControllerFrame &frame : frames) {
    ++m_totalFrames;
    emit frameReceived(frame.cmdId, frame.seq, frame.payload);

    if (frame.cmdId != kCustomControllerCmdId) {
      continue;
    }

    m_policy.observeSequence(frame.seq);

    CustomControllerState state;
    if (!CustomControllerLinkPolicy::parseControlData(frame.payload, state)) {
      qWarning() << "[controller-link] 0x0302 控制段长度非法:"
                 << frame.payload.size();
      continue;
    }

    ++m_controlFrames;
    m_lastState = state;
    emit controlStateUpdated(state);
    emit controlPayloadReceived(frame.payload);
  }
}

void CustomControllerReceiver::updateLinkAlive(bool alive,
                                               const QString &reason) {
  if (m_linkAlive == alive) {
    return;
  }

  m_linkAlive = alive;
  if (alive) {
    qInfo().noquote() << "[controller-link] link up";
  } else {
    qWarning().noquote() << "[controller-link] link down"
                         << (reason.isEmpty() ? QString() : reason);
  }
  emit linkStateChanged(alive);
}

void CustomControllerReceiver::reportError(const QString &message) {
  m_lastError = message;
  // 自动发现阶段逐条失败不单独上报，由调用方汇总成一条诊断信息。
  if (m_suppressErrors) {
    return;
  }
  qWarning().noquote() << "[controller-link]" << message;
  emit errorOccurred(message);
}

} // namespace RM