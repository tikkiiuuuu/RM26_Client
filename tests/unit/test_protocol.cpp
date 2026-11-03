#include "network/Protocol.h"
#include "robomaster.pb.h"
#include <QtTest>

/**
 * @brief Protocol 单元测试类
 *
 * 测试 Protocol 类的序列化和反序列化功能。
 */
class TestProtocol : public QObject {
  Q_OBJECT

private slots:
  /**
   * @brief 测试序列化和反序列化
   */
  void testSerializeAndParse() {
    // 1. 创建一个 RoboMasterMessage 对象
    robomaster::RoboMasterMessage originalMsg;
    robomaster::RobotStatus *status = originalMsg.mutable_robot_status();
    status->set_id(1);
    status->set_hp(100);
    status->set_max_hp(200);

    // 2. 序列化
    QByteArray data = Protocol::serializePacket(originalMsg);
    QVERIFY(!data.isEmpty());

    // 3. 反序列化
    robomaster::RoboMasterMessage parsedMsg;
    bool success = Protocol::parsePacket(data, parsedMsg);

    // 4. 验证
    QVERIFY(success);
    QVERIFY(parsedMsg.has_robot_status());
    QCOMPARE(parsedMsg.robot_status().id(), 1);
    QCOMPARE(parsedMsg.robot_status().hp(), 100);
    QCOMPARE(parsedMsg.robot_status().max_hp(), 200);
  }

  /**
   * @brief 测试无效数据解析
   */
  void testParseInvalidData() {
    QByteArray invalidData = "Invalid Data";
    robomaster::RoboMasterMessage parsedMsg;
    bool success = Protocol::parsePacket(invalidData, parsedMsg);
    QVERIFY(!success);
  }

  /**
   * @brief 测试空数据解析
   */
  void testParseEmptyData() {
    QByteArray emptyData;
    robomaster::RoboMasterMessage parsedMsg;
    bool success = Protocol::parsePacket(emptyData, parsedMsg);
    QVERIFY(!success); // 应该失败，因为 Protobuf 需要有效数据
  }

  /**
   * @brief 2027 结构体长度守卫
   * @details 这些长度直接决定按偏移硬读时的正确性。
   *          2027 有 8 处长度发生变化，若结构体定义漏改，会静默错读后续字段，
   *          编译器不会报错。此处用运行时断言与编译期 static_assert 双重保护。
   */
  void test2027StructSizes() {
    // 2027 变更项
    QCOMPARE(sizeof(event_data_t), size_t(8));   // 0x0101: 4 → 8
    QCOMPARE(sizeof(hurt_data_t), size_t(7));    // 0x0206: 1 → 7
    QCOMPARE(sizeof(buff_t), size_t(7));         // 0x0204: 8 → 7
    QCOMPARE(sizeof(rfid_status_t), size_t(6));  // 0x0209: 5 → 6
    QCOMPARE(sizeof(radar_decision_t), size_t(8)); // 0x020E: 新增/1 → 8
    QCOMPARE(sizeof(game_robot_HP_t), size_t(24)); // 0x0003: 20 → 24

    // 长度未变但字段语义重排
    QCOMPARE(sizeof(ground_robot_position_t), size_t(40)); // 0x020B
    QCOMPARE(sizeof(map_robot_data_t), size_t(24));        // 0x0305
    QCOMPARE(sizeof(robot_pos_t), size_t(12));             // 0x0203（概览表曾误写 16）
    QCOMPARE(sizeof(referee_warning_t), size_t(3));        // 0x0104 不变
    QCOMPARE(sizeof(power_heat_data_t), size_t(14));       // 0x0202 不变
  }

  /**
   * @brief 2027：0x0209 的第二字段必须是 16 位
   * @details 2026 用 quint8 装「对方隧道 6 个点」，2027 扩到 16 bit 装 9 个点。
   *          若仍是 8 位，第 5 字节会被静默丢弃，对方隧道数据全部丢失。
   */
  void testRfidSecondWordIs16Bit() {
    rfid_status_t rfid{};
    rfid.rfid_status_2 = 0x1FF; // 9 个点，超出 8 位范围
    QCOMPARE(rfid.rfid_status_2, quint16(0x1FF));
    QVERIFY(sizeof(rfid.rfid_status_2) == sizeof(quint16));
  }

  /**
   * @brief 2027：0x0206 命中位置为局部坐标（mm）
   * @details 每个装甲模块各自的坐标系，不是全局坐标。
   */
  void testHurtDataCarriesHitPosition() {
    QCOMPARE(sizeof(hurt_data_t), size_t(7));
    hurt_data_t hurt{};
    hurt.armor_id = 3;
    hurt.HP_deduction_reason = 0;
    hurt.hit_sequence = 42;
    hurt.hit_position_x = -150; // mm，允许负值
    hurt.hit_position_y = 80;
    QCOMPARE(hurt.armor_id, quint8(3));
    QCOMPARE(hurt.hit_sequence, quint16(42));
    QCOMPARE(hurt.hit_position_x, qint16(-150));
    QCOMPARE(hurt.hit_position_y, qint16(80));
  }

  /**
   * @brief 2027：新增装甲加固区字段
   * @details 加固区伤害 ×0.5，区外 ×1.5；瞄准未加固区收益是 3 倍。
   */
  void testRadarDecisionFortifyRegion() {
    QCOMPARE(sizeof(radar_decision_t), size_t(8));
    radar_decision_t decision{};
    decision.radar_info_2 = 0x03; // bit0 有加固区 + bit1-3 剩余 1 次
    decision.fortify_center_x = 1200;
    decision.fortify_center_y = 800;
    decision.fortify_radius = 250;
    QCOMPARE(decision.radar_info_2 & 0x01, quint8(1)); // 存在加固区
    QCOMPARE((decision.radar_info_2 >> 1) & 0x07, quint8(1)); // 剩余机会数
    QCOMPARE(decision.fortify_radius, quint16(250));
  }
};

QTEST_MAIN(TestProtocol)
#include "test_protocol.moc"
