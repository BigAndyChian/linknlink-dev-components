#include <type_traits>
#include "app_util.h"
#include "entity_helpers.h"
#include "esphome/core/helpers.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/components/remote_base/remote_base.h"

#ifdef PROTOCOL_DUMP_ENABLE
#include "esphome/components/remote_base/abbwelcome_protocol.h"
#include "esphome/components/remote_base/aeha_protocol.h"
#include "esphome/components/remote_base/beo4_protocol.h"
#include "esphome/components/remote_base/byronsx_protocol.h"
#include "esphome/components/remote_base/canalsat_protocol.h"
#include "esphome/components/remote_base/coolix_protocol.h"
#include "esphome/components/remote_base/dish_protocol.h"
#include "esphome/components/remote_base/dooya_protocol.h"
#include "esphome/components/remote_base/drayton_protocol.h"
#include "esphome/components/remote_base/gobox_protocol.h"
#include "esphome/components/remote_base/haier_protocol.h"
#include "esphome/components/remote_base/jvc_protocol.h"
#include "esphome/components/remote_base/keeloq_protocol.h"
#include "esphome/components/remote_base/lg_protocol.h"
#include "esphome/components/remote_base/magiquest_protocol.h"
#include "esphome/components/remote_base/midea_protocol.h"
#include "esphome/components/remote_base/mirage_protocol.h"
#include "esphome/components/remote_base/nec_protocol.h"
#include "esphome/components/remote_base/nexa_protocol.h"
#include "esphome/components/remote_base/panasonic_protocol.h"
#include "esphome/components/remote_base/pioneer_protocol.h"
#include "esphome/components/remote_base/pronto_protocol.h"
#include "esphome/components/remote_base/raw_protocol.h"
#include "esphome/components/remote_base/rc5_protocol.h"
#include "esphome/components/remote_base/rc6_protocol.h"
#include "esphome/components/remote_base/rc_switch_protocol.h"
#include "esphome/components/remote_base/roomba_protocol.h"
#include "esphome/components/remote_base/samsung36_protocol.h"
#include "esphome/components/remote_base/samsung_protocol.h"
#include "esphome/components/remote_base/sony_protocol.h"
#include "esphome/components/remote_base/toshiba_ac_protocol.h"
#include "esphome/components/remote_base/toto_protocol.h"
#endif

#include "esphome/components/coolix/coolix.h"
#include "esphome/components/ballu/ballu.h"
#include "esphome/components/daikin/daikin.h"
#include "esphome/components/daikin_arc/daikin_arc.h"
#include "esphome/components/daikin_brc/daikin_brc.h"
#include "esphome/components/delonghi/delonghi.h"
#include "esphome/components/emmeti/emmeti.h"
#include "esphome/components/fujitsu_general/fujitsu_general.h"
#include "esphome/components/hitachi_ac344/hitachi_ac344.h"
#include "esphome/components/hitachi_ac424/hitachi_ac424.h"
#include "esphome/components/climate_ir_lg/climate_ir_lg.h"
#include "esphome/components/midea_ir/midea_ir.h"
#include "esphome/components/mitsubishi/mitsubishi.h"
#include "esphome/components/noblex/noblex.h"
#include "esphome/components/tcl112/tcl112.h"
#include "esphome/components/toshiba/toshiba.h"
#include "esphome/components/whirlpool/whirlpool.h"
#include "esphome/components/yashima/yashima.h"
#include "esphome/components/whynter/whynter.h"
#include "esphome/components/zhlt01/zhlt01.h"
#include "esphome/components/gree/gree.h"

using namespace esphome;

static const char *TAG = "ir_pro_parse";

static remote_base::RemoteReceiverBase *remote_receiver_id_test;

// Helper to instantiate and register a climate test listener if supported
template<typename ClimateType>
static void add_test_listener(remote_base::RemoteReceiverBase *receiver, const char *name) {
    if constexpr (std::is_convertible_v<ClimateType*, remote_base::RemoteReceiverListener*>) {
        auto *c = new ClimateType();
        EntityHelper::set_name(c, name);
        receiver->register_listener(c);
    }
}

#ifdef PROTOCOL_DUMP_ENABLE
template<typename DumperType>
static void add_test_dumper(remote_base::RemoteReceiverBase *receiver) {
    receiver->register_dumper(new DumperType());
}
#endif

// Derived class to access protected RemoteReceiverBase methods for raw signal testing
class MyRemoteReceiverTest : public remote_base::RemoteReceiverBase {
 public:
    void parse_custom_data(const int *irSrc, int size) {
        this->temp_.clear();
        this->temp_.reserve(size + 1);
        for (int i = 0; i < size; i++) {
            if (i % 2 == 0) this->temp_.push_back(irSrc[i]);
            else this->temp_.push_back(-irSrc[i]);
        }
        this->call_listeners_dumpers_();
    }
};

extern "C" void ir_proto_entities_register(void)
{
    remote_receiver_id_test = new remote_base::RemoteReceiverBase(nullptr);

#ifdef PROTOCOL_DUMP_ENABLE
    add_test_dumper<remote_base::ProntoDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::Beo4Dumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::ByronSXDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::CanalSatDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::CanalSatLDDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::CoolixDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::DishDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::DooyaDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::JVCDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::LGDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::MagiQuestDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::KeeloqDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::NECDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::PioneerDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::GoboxDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::RoombaDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::SonyDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::RawDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::DraytonDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::RC5Dumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::RC6Dumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::RCSwitchDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::SamsungDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::Samsung36Dumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::ToshibaAcDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::PanasonicDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::NexaDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::MideaDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::AEHADumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::HaierDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::ABBWelcomeDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::MirageDumper>(remote_receiver_id_test);
    add_test_dumper<remote_base::TotoDumper>(remote_receiver_id_test);
#endif

    remote_receiver_id_test->set_tolerance(25, remote_base::TOLERANCE_MODE_PERCENTAGE);

    // Register protocol test listeners
    add_test_listener<coolix::CoolixClimate>(remote_receiver_id_test, "coolix");
    add_test_listener<ballu::BalluClimate>(remote_receiver_id_test, "ballu");
    add_test_listener<daikin::DaikinClimate>(remote_receiver_id_test, "daikin");
    add_test_listener<daikin_arc::DaikinArcClimate>(remote_receiver_id_test, "daikin_arc");
    add_test_listener<daikin_brc::DaikinBrcClimate>(remote_receiver_id_test, "daikin_brc");
    add_test_listener<delonghi::DelonghiClimate>(remote_receiver_id_test, "delonghi");
    add_test_listener<emmeti::EmmetiClimate>(remote_receiver_id_test, "emmeti");
    add_test_listener<fujitsu_general::FujitsuGeneralClimate>(remote_receiver_id_test, "fujitsu_general");
    add_test_listener<gree::GreeClimate>(remote_receiver_id_test, "gree");
    add_test_listener<hitachi_ac344::HitachiClimate>(remote_receiver_id_test, "hitachi_ac344");
    add_test_listener<hitachi_ac424::HitachiClimate>(remote_receiver_id_test, "hitachi_ac424");
    add_test_listener<climate_ir_lg::LgIrClimate>(remote_receiver_id_test, "lg_ir");
    add_test_listener<midea_ir::MideaIR>(remote_receiver_id_test, "midea_ir");
    add_test_listener<mitsubishi::MitsubishiClimate>(remote_receiver_id_test, "mitsubishi");
    add_test_listener<noblex::NoblexClimate>(remote_receiver_id_test, "noblex");
    add_test_listener<tcl112::Tcl112Climate>(remote_receiver_id_test, "tcl112");
    add_test_listener<toshiba::ToshibaClimate>(remote_receiver_id_test, "toshiba");
    add_test_listener<whirlpool::WhirlpoolClimate>(remote_receiver_id_test, "whirlpool");
    add_test_listener<yashima::YashimaClimate>(remote_receiver_id_test, "yashima");
    add_test_listener<whynter::Whynter>(remote_receiver_id_test, "whynter");
    add_test_listener<zhlt01::ZHLT01Climate>(remote_receiver_id_test, "zhlt01");
}

extern "C" void ir_proto_parse_test(const int *irSrc, int size) {
    if (remote_receiver_id_test == nullptr) return;
    static_cast<MyRemoteReceiverTest*>(remote_receiver_id_test)->parse_custom_data(irSrc, size);
    ESP_LOGW(TAG, "IrProtocolParseTest finish");
}
