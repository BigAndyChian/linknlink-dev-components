#include <stdint.h>
#include <string>
#include <unordered_map>
#include <map>

#include "app_util.h"
#include "esphome.h"
#include "esphome/core/helpers.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/components/remote_base/remote_base.h"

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

#include "ir_ac.h"
#include "ir_ac_list.h"

using namespace esphome;

// Structure to track dynamically created AC instance components
struct ActiveAcInstance {
    esphome::climate::Climate *climate = nullptr;
    esphome::Device *device = nullptr;
    IrAcDeleteButton *delete_button = nullptr;
};

static std::unordered_map<std::string, ActiveAcInstance> s_active_instances;

// Generic registration template for any climate component type
template<typename ClimateType, void (*ConfigFn)(ClimateType*) = nullptr>
static void register_ac(const char *name, const char *id, const char *btn_id) {
    auto &inst = s_active_instances[id];
    if (inst.climate == nullptr) {
        auto *c = new ClimateType();
        if constexpr (ConfigFn != nullptr) {
            ConfigFn(c);
        }
        inst.climate = c;
    }
    if (inst.delete_button == nullptr) {
        inst.delete_button = new IrAcDeleteButton(id);
    }
    if (inst.device == nullptr) {
        inst.device = new esphome::Device();
    }
    IrAcSetupAcClimate(static_cast<ClimateType*>(inst.climate), name, id, inst.device, inst.delete_button, btn_id);
}

// Generic unregistration function
static void unregister_ac(const char *id) {
    auto it = s_active_instances.find(id);
    if (it != s_active_instances.end()) {
        if (it->second.climate) esphome::AppHelper::unregister_climate(it->second.climate);
        if (it->second.device) esphome::AppHelper::unregister_device(it->second.device);
        if (it->second.delete_button) esphome::AppHelper::unregister_button(it->second.delete_button);
    }
}

// Model-specific configuration callbacks
static void cfg_daikin_brc_c(daikin_brc::DaikinBrcClimate *c) { c->set_fahrenheit(false); }
static void cfg_daikin_brc_f(daikin_brc::DaikinBrcClimate *c) { c->set_fahrenheit(true); }

static void cfg_gree_generic(gree::GreeClimate *c) { c->set_model(gree::GREE_GENERIC); }
static void cfg_gree_yan(gree::GreeClimate *c)     { c->set_model(gree::GREE_YAN); }
static void cfg_gree_yaa(gree::GreeClimate *c)     { c->set_model(gree::GREE_YAA); }
static void cfg_gree_yac(gree::GreeClimate *c)     { c->set_model(gree::GREE_YAC); }
static void cfg_gree_yac1fb9(gree::GreeClimate *c) { c->set_model(gree::GREE_YAC1FB9); }
static void cfg_gree_yx1ff(gree::GreeClimate *c)   { c->set_model(gree::GREE_YX1FF); }
static void cfg_gree_yag(gree::GreeClimate *c)     { c->set_model(gree::GREE_YAG); }

static void cfg_lg(climate_ir_lg::LgIrClimate *c) {
    c->set_header_high(8000);
    c->set_header_low(4000);
    c->set_bit_high(600);
    c->set_bit_one_low(1600);
    c->set_bit_zero_low(550);
}

static void cfg_midea_c(midea_ir::MideaIR *c) { c->set_fahrenheit(false); }
static void cfg_midea_f(midea_ir::MideaIR *c) { c->set_fahrenheit(true); }

static void cfg_mitsubishi(mitsubishi::MitsubishiClimate *c) {
    c->set_fan_mode(mitsubishi::MITSUBISHI_FAN_3L);
    c->set_supports_dry(false);
    c->set_supports_fan_only(false);
    c->set_horizontal_default(mitsubishi::HORIZONTAL_DIRECTION_MIDDLE);
    c->set_vertical_default(mitsubishi::VERTICAL_DIRECTION_MIDDLE);
}

static void cfg_toshiba_generic(toshiba::ToshibaClimate *c)        { c->set_model(toshiba::MODEL_GENERIC); }
static void cfg_toshiba_pt1411hwru_c(toshiba::ToshibaClimate *c)   { c->set_model(toshiba::MODEL_RAC_PT1411HWRU_C); }
static void cfg_toshiba_pt1411hwru_f(toshiba::ToshibaClimate *c)   { c->set_model(toshiba::MODEL_RAC_PT1411HWRU_F); }
static void cfg_toshiba_ras_2819t(toshiba::ToshibaClimate *c)      { c->set_model(toshiba::MODEL_RAS_2819T); }

static void cfg_whirlpool_dg11j1_3a(whirlpool::WhirlpoolClimate *c) { c->set_model(whirlpool::MODEL_DG11J1_3A); }
static void cfg_whirlpool_dg11j1_91(whirlpool::WhirlpoolClimate *c) { c->set_model(whirlpool::MODEL_DG11J1_91); }

static void cfg_whynter_c(whynter::Whynter *c) { c->set_fahrenheit(false); }
static void cfg_whynter_f(whynter::Whynter *c) { c->set_fahrenheit(true); }

// Table descriptor for all supported AC models
struct AcDescriptor {
    const char *key;
    const char *displayName;
    const char *objectId;
    const char *deleteBtnId;
    void (*regFn)(const char *, const char *, const char *);
};

static const AcDescriptor AC_DESCRIPTORS[] = {
    {"Ballu",                "Air Conditioner (Ballu)",                "air_conditioner_ballu",                "air_conditioner_ballu_delete",                register_ac<ballu::BalluClimate>},
    {"Coolix",               "Air Conditioner (Coolix)",               "air_conditioner_coolix",               "air_conditioner_coolix_delete",               register_ac<coolix::CoolixClimate>},
    {"Daikin",               "Air Conditioner (Daikin)",               "air_conditioner_daikin",               "air_conditioner_daikin_delete",               register_ac<daikin::DaikinClimate>},
    {"Daikin ARC",           "Air Conditioner (Daikin ARC)",           "air_conditioner_daikin_arc",           "air_conditioner_daikin_arc_delete",           register_ac<daikin_arc::DaikinArcClimate>},
    {"Daikin BRC",              "Air Conditioner (Daikin BRC)",              "air_conditioner_daikin_brc",              "air_conditioner_daikin_brc_delete",              register_ac<daikin_brc::DaikinBrcClimate, cfg_daikin_brc_c>},
    {"Daikin BRC (Fahrenheit)", "Air Conditioner (Daikin BRC Fahrenheit)", "air_conditioner_daikin_brc_fahrenheit",   "air_conditioner_daikin_brc_fahrenheit_delete",   register_ac<daikin_brc::DaikinBrcClimate, cfg_daikin_brc_f>},
    {"DeLonghi",             "Air Conditioner (DeLonghi)",             "air_conditioner_delonghi",             "air_conditioner_delonghi_delete",             register_ac<delonghi::DelonghiClimate>},
    {"Emmeti",               "Air Conditioner (Emmeti)",               "air_conditioner_emmeti",               "air_conditioner_emmeti_delete",               register_ac<emmeti::EmmetiClimate>},
    {"Fujitsu General",      "Air Conditioner (Fujitsu General)",      "air_conditioner_fujitsu_general",      "air_conditioner_fujitsu_general_delete",      register_ac<fujitsu_general::FujitsuGeneralClimate>},
    {"Gree Generic",         "Air Conditioner (Gree Generic)",         "air_conditioner_gree_generic",         "air_conditioner_gree_generic_delete",         register_ac<gree::GreeClimate, cfg_gree_generic>},
    {"Gree YAN",             "Air Conditioner (Gree YAN)",             "air_conditioner_gree_yan",             "air_conditioner_gree_yan_delete",             register_ac<gree::GreeClimate, cfg_gree_yan>},
    {"Gree YAA",             "Air Conditioner (Gree YAA)",             "air_conditioner_gree_yaa",             "air_conditioner_gree_yaa_delete",             register_ac<gree::GreeClimate, cfg_gree_yaa>},
    {"Gree YAC",             "Air Conditioner (Gree YAC)",             "air_conditioner_gree_yac",             "air_conditioner_gree_yac_delete",             register_ac<gree::GreeClimate, cfg_gree_yac>},
    {"Gree YAC1FB9",         "Air Conditioner (Gree YAC1FB9)",         "air_conditioner_gree_yac1fb9",         "air_conditioner_gree_yac1fb9_delete",         register_ac<gree::GreeClimate, cfg_gree_yac1fb9>},
    {"Gree YX1FF",           "Air Conditioner (Gree YX1FF)",           "air_conditioner_gree_yx1ff",           "air_conditioner_gree_yx1ff_delete",           register_ac<gree::GreeClimate, cfg_gree_yx1ff>},
    {"Gree YAG",             "Air Conditioner (Gree YAG)",             "air_conditioner_gree_yag",             "air_conditioner_gree_yag_delete",             register_ac<gree::GreeClimate, cfg_gree_yag>},
    {"Hitachi AC344",        "Air Conditioner (Hitachi AC344)",        "air_conditioner_hitachi_ac344",        "air_conditioner_hitachi_ac344_delete",        register_ac<hitachi_ac344::HitachiClimate>},
    {"Hitachi AC424",        "Air Conditioner (Hitachi AC424)",        "air_conditioner_hitachi_ac424",        "air_conditioner_hitachi_ac424_delete",        register_ac<hitachi_ac424::HitachiClimate>},
    {"LG",                   "Air Conditioner (LG)",                   "air_conditioner_lg_ir",                "air_conditioner_lg_ir_delete",                register_ac<climate_ir_lg::LgIrClimate, cfg_lg>},
    {"Midea",                    "Air Conditioner (Midea)",                    "air_conditioner_midea_ir",                "air_conditioner_midea_ir_delete",                register_ac<midea_ir::MideaIR, cfg_midea_c>},
    {"Midea (Fahrenheit)",       "Air Conditioner (Midea Fahrenheit)",         "air_conditioner_midea_ir_fahrenheit",     "air_conditioner_midea_ir_fahrenheit_delete",     register_ac<midea_ir::MideaIR, cfg_midea_f>},
    {"Mitsubishi",               "Air Conditioner (Mitsubishi)",               "air_conditioner_mitsubishi",              "air_conditioner_mitsubishi_delete",              register_ac<mitsubishi::MitsubishiClimate, cfg_mitsubishi>},
    {"Noblex",                   "Air Conditioner (Noblex)",                   "air_conditioner_noblex",                  "air_conditioner_noblex_delete",                  register_ac<noblex::NoblexClimate>},
    {"Toshiba Generic",          "Air Conditioner (Toshiba Generic)",          "air_conditioner_toshiba_generic",         "air_conditioner_toshiba_generic_delete",         register_ac<toshiba::ToshibaClimate, cfg_toshiba_generic>},
    {"Toshiba PT1411HWRU",       "Air Conditioner (Toshiba PT1411HWRU)",       "air_conditioner_toshiba_pt1411hwru",      "air_conditioner_toshiba_pt1411hwru_delete",      register_ac<toshiba::ToshibaClimate, cfg_toshiba_pt1411hwru_c>},
    {"Toshiba PT1411HWRU (Fahrenheit)", "Air Conditioner (Toshiba PT1411HWRU Fahrenheit)", "air_conditioner_toshiba_pt1411hwru_fahrenheit", "air_conditioner_toshiba_pt1411hwru_fahrenheit_delete", register_ac<toshiba::ToshibaClimate, cfg_toshiba_pt1411hwru_f>},
    {"Toshiba RAS-2819T",        "Air Conditioner (Toshiba RAS-2819T)",        "air_conditioner_toshiba_ras_2819t",       "air_conditioner_toshiba_ras_2819t_delete",       register_ac<toshiba::ToshibaClimate, cfg_toshiba_ras_2819t>},
    {"Whirlpool DG11J1-3A",      "Air Conditioner (Whirlpool DG11J1-3A)",      "air_conditioner_whirlpool_dg11j1_3a",     "air_conditioner_whirlpool_dg11j1_3a_delete",     register_ac<whirlpool::WhirlpoolClimate, cfg_whirlpool_dg11j1_3a>},
    {"Whirlpool DG11J1-91",      "Air Conditioner (Whirlpool DG11J1-91)",      "air_conditioner_whirlpool_dg11j1_91",     "air_conditioner_whirlpool_dg11j1_91_delete",     register_ac<whirlpool::WhirlpoolClimate, cfg_whirlpool_dg11j1_91>},
    {"Yashima",                  "Air Conditioner (Yashima)",                  "air_conditioner_yashima",                 "air_conditioner_yashima_delete",                 register_ac<yashima::YashimaClimate>},
    {"Whynter",                  "Air Conditioner (Whynter)",                  "air_conditioner_whynter",                 "air_conditioner_whynter_delete",                 register_ac<whynter::Whynter, cfg_whynter_c>},
    {"Whynter (Fahrenheit)",     "Air Conditioner (Whynter Fahrenheit)",       "air_conditioner_whynter_fahrenheit",      "air_conditioner_whynter_fahrenheit_delete",      register_ac<whynter::Whynter, cfg_whynter_f>},
    {"Tcl112",               "Air Conditioner (Tcl112)",               "air_conditioner_tcl112",               "air_conditioner_tcl112_delete",               register_ac<tcl112::Tcl112Climate>},
    {"Electrolux",           "Air Conditioner (Electrolux)",           "air_conditioner_electrolux",           "air_conditioner_electrolux_delete",           register_ac<tcl112::Tcl112Climate>},
    {"TCL",                  "Air Conditioner (TCL)",                  "air_conditioner_tcl",                  "air_conditioner_tcl_delete",                  register_ac<tcl112::Tcl112Climate>},
    {"Fuego",                "Air Conditioner (Fuego)",                "air_conditioner_fuego",                "air_conditioner_fuego_delete",                register_ac<tcl112::Tcl112Climate>},
    {"Eurom",                "Air Conditioner (Eurom)",                "air_conditioner_eurom",                "air_conditioner_eurom_delete",                register_ac<zhlt01::ZHLT01Climate>},
    {"Chigo",                "Air Conditioner (Chigo)",                "air_conditioner_chigo",                "air_conditioner_chigo_delete",                register_ac<zhlt01::ZHLT01Climate>},
    {"Tristar",              "Air Conditioner (Tristar)",              "air_conditioner_tristar",              "air_conditioner_tristar_delete",              register_ac<zhlt01::ZHLT01Climate>},
    {"Tecnomaster",          "Air Conditioner (Tecnomaster)",          "air_conditioner_tecnomaster",          "air_conditioner_tecnomaster_delete",          register_ac<zhlt01::ZHLT01Climate>},
    {"Elgin",                "Air Conditioner (Elgin)",                "air_conditioner_elgin",                "air_conditioner_elgin_delete",                register_ac<zhlt01::ZHLT01Climate>},
    {"Geant",                "Air Conditioner (Geant)",                "air_conditioner_geant",                "air_conditioner_geant_delete",                register_ac<zhlt01::ZHLT01Climate>},
    {"Tekno",                "Air Conditioner (Tekno)",                "air_conditioner_tekno",                "air_conditioner_tekno_delete",                register_ac<zhlt01::ZHLT01Climate>},
    {"Topair",               "Air Conditioner (Topair)",               "air_conditioner_topair",               "air_conditioner_topair_delete",               register_ac<zhlt01::ZHLT01Climate>},
    {"Proma",                "Air Conditioner (Proma)",                "air_conditioner_proma",                "air_conditioner_proma_delete",                register_ac<zhlt01::ZHLT01Climate>},
    {"Sumikura",             "Air Conditioner (Sumikura)",             "air_conditioner_sumikura",             "air_conditioner_sumikura_delete",             register_ac<zhlt01::ZHLT01Climate>},
    {"JBS",                  "Air Conditioner (JBS)",                  "air_conditioner_jbs",                  "air_conditioner_jbs_delete",                  register_ac<zhlt01::ZHLT01Climate>},
    {"Turbo Air",            "Air Conditioner (Turbo Air)",            "air_conditioner_turboair",             "air_conditioner_turboair_delete",             register_ac<zhlt01::ZHLT01Climate>},
    {"Nakatomy",             "Air Conditioner (Nakatomy)",             "air_conditioner_nakatomy",             "air_conditioner_nakatomy_delete",             register_ac<zhlt01::ZHLT01Climate>},
    {"Celestial Air",        "Air Conditioner (Celestial Air)",        "air_conditioner_celestialair",         "air_conditioner_celestialair_delete",         register_ac<zhlt01::ZHLT01Climate>},
    {"Ager",                 "Air Conditioner (Ager)",                 "air_conditioner_ager",                 "air_conditioner_ager_delete",                 register_ac<zhlt01::ZHLT01Climate>},
    {"Blueway",              "Air Conditioner (Blueway)",              "air_conditioner_blueway",              "air_conditioner_blueway_delete",              register_ac<zhlt01::ZHLT01Climate>},
    {"Airlux",               "Air Conditioner (Airlux)",               "air_conditioner_airlux",               "air_conditioner_airlux_delete",               register_ac<zhlt01::ZHLT01Climate>},
    {"ZHLT01",               "Air Conditioner (ZHLT01)",               "air_conditioner_zhlt01",               "air_conditioner_zhlt01_delete",               register_ac<zhlt01::ZHLT01Climate>},
};

static std::map<std::string, AcConfig> build_ac_handlers() {
    std::map<std::string, AcConfig> handlers;
    for (const auto &d : AC_DESCRIPTORS) {
        handlers[d.key] = AcConfig{
            d.displayName,
            d.objectId,
            d.deleteBtnId,
            d.regFn,
            [id = d.objectId]() { unregister_ac(id); }
        };
    }
    return handlers;
}

const std::map<std::string, AcConfig> g_ir_ac_handlers = build_ac_handlers();
