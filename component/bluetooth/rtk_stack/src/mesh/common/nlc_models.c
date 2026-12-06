/*
 * Copyright (c) 2026, Realtek Semiconductor Corporation
 *
 * SPDX-License-Identifier: LicenseRef-Realtek-5-Clause
 */

#include "nlc_models.h"
#include "model_property.h"
#include "generic_power_on_off.h"
#include "generic_level.h"
#include "scene.h"
#include "sensor.h"
#include "light_lc_fsm.h"
#include "light_lc.h"
#include "light_lightness.h"
#include "light_ctl.h"
#include "light_hsl.h"

// ALS Ambient Light Sensor:        net key num >= 2, app key num >= 3, rpl >= 32,  proxy filter >= 8 per link, nmc >= 64
// BLC Basic Lightness Controller:  net key num >= 2, app key num >= 3, rpl >= 255, sub addr num >= 32, proxy filter >= 8 per link, nmc >= 64
// BSS Basic Scene Selector:        net key num >= 2, app key num >= 3, rpl >= 32,  proxy filter >= 8 per link, nmc >= 64
// DIC Dimming Control:             net key num >= 2, app key num >= 3, rpl >= 32,  proxy filter >= 8 per link, nmc >= 64
// ENM Energy Monitor:              net key num >= 2, app key num >= 3, rpl >= 32,  proxy filter >= 8 per link, nmc >= 64
// OCS Occupancy Sensor:            net key num >= 2, app key num >= 3, rpl >= 32,  proxy filter >= 8 per link, nmc >= 64

/*************** Ambient Light Sensor ****************/
mesh_model_info_t als_sensor_server;
mesh_model_info_t als_sensor_setup_server;

uint8_t als_present_ambient_light_level;
uint8_t als_sensor_gain;
static sensor_setting_t als_settings[2];

static sensor_db_t als_sensor;

static int32_t als_sensor_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                      void *pargs)
{
    switch (type)
    {
    case SENSOR_SERVER_GET:
        // sensor_server_get_t *pdata = pargs;
        break;
    case SENSOR_SERVER_GET_COLUMN:
        // sensor_server_get_column_t *pdata = pargs;
        break;
    case SENSOR_SERVER_GET_SERIES:
        // sensor_server_get_series_t *pdata = pargs;
        break;
    case SENSOR_SERVER_SET_CADENCE:
        // sensor_server_set_cadence_t *pdata = pargs;
        break;
    case SENSOR_SERVER_SET_SETTING:
        // sensor_server_set_setting_t *pdata = pargs;
        break;
    case SENSOR_SERVER_COMPARE_CADENCE:
        // sensor_server_compare_cadence_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

void als_models_init(uint8_t element_index)
{
    als_sensor_server.model_data_cb = als_sensor_server_data;
    als_sensor_server.corresponding_present = 1;
    als_sensor_server.corresponding_group_id = 0;
    als_sensor_setup_server.model_data_cb = als_sensor_server_data;
    als_sensor_setup_server.corresponding_present = 1;
    als_sensor_setup_server.corresponding_group_id = 0;
    als_sensor_setup_server.extended_item_count = 1;
    als_sensor_setup_server.pmodel_extended_info = &als_sensor_server;

    sensor_server_reg(element_index, &als_sensor_server);
    sensor_setup_server_reg(element_index, &als_sensor_setup_server);

    // ambient light level
    als_settings[0].setting_property_id = MODEL_PROPERTY_PRESENT_AMBIENT_LIGHT_LEVEL;
    als_settings[0].setting_access = SENSOR_SETTING_ACCESS_READ_WRITE;
    als_settings[0].setting_raw_len = 1;
    als_settings[0].setting_raw = &als_present_ambient_light_level;

    // sensor gain
    als_settings[1].setting_property_id = MODEL_PROPERTY_SENSOR_GAIN;
    als_settings[1].setting_access = SENSOR_SETTING_ACCESS_READ_WRITE;
    als_settings[1].setting_raw_len = 1;
    als_settings[1].setting_raw = &als_sensor_gain;

    als_sensor.descriptor.property_id = MODEL_PROPERTY_PRESENT_AMBIENT_LIGHT_LEVEL;
    als_sensor.descriptor.positive_tolerance = 100;
    als_sensor.descriptor.negative_tolerance = 100;
    als_sensor.descriptor.sampling_function = SENSOR_SAMPLING_INSTANTANEOUS;
    als_sensor.descriptor.measurement_period = 10;
    als_sensor.descriptor.update_interval = 60;
    als_sensor.sensor_raw_data_len = 3;
    als_sensor.num_settings = 2;
    als_sensor.settings = als_settings;
    als_sensor.cadence = NULL;
    als_sensor.pub_count = 0;

    sensor_server_set_db(&als_sensor_server, &als_sensor, 1);
    sensor_setup_server_set_db(&als_sensor_setup_server, &als_sensor, 1);

    // add als profile to compo data page2
    mesh_profile_version_t als_version = {1, 0, 0};
    uint8_t element_offset = element_index;
    compo_data_page2_entry_add(MESH_PROFILE_NLC_AMBIENT_LIGHT_SENSOR_V_1_0, &als_version,
                               sizeof(element_offset), &element_offset, 0, NULL);
}

/*************** Basic Scene Selector Control ****************/
mesh_model_info_t bss_scene_client;

static int32_t bss_scene_client_data(const mesh_model_info_p pmodel_info,
                                     uint32_t type, void *pargs)
{
    UNUSED(pmodel_info);
    switch (type)
    {
    case SCENE_CLIENT_STATUS:
        // scene_client_status_t *pdata = pargs;
        break;
    case SCENE_CLIENT_REGISTER_STATUS:
        // scene_client_register_status_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

void bss_models_init(uint8_t element_index)
{
    bss_scene_client.model_data_cb = bss_scene_client_data;
    scene_client_reg(element_index, &bss_scene_client);

    // add bss profile to compo data page2
    mesh_profile_version_t bss_version = {1, 0, 0};
    uint8_t element_offset = element_index;
    uint16_t num_scenes = 10;
    compo_data_page2_entry_add(MESH_PROFILE_NLC_BASIC_SCENE_SELECTOR_V_1_0, &bss_version,
                               sizeof(element_offset), &element_offset, sizeof(num_scenes), (uint8_t *)&num_scenes);
}

/*************** Dimming Control ****************/
mesh_model_info_t dic_generic_level_client;

static int32_t dic_generic_level_client_data(const mesh_model_info_p pmodel_info,
                                             uint32_t type, void *pargs)
{
    UNUSED(pmodel_info);
    switch (type)
    {
    case GENERIC_LEVEL_CLIENT_STATUS:
        // generic_level_client_status_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

void dic_models_init(uint8_t element_index)
{
    dic_generic_level_client.model_data_cb = dic_generic_level_client_data;
    generic_level_client_reg(element_index, &dic_generic_level_client);

    // add dic profile to compo data page2
    mesh_profile_version_t dic_version = {1, 0, 0};
    uint8_t element_offset = element_index;
    compo_data_page2_entry_add(MESH_PROFILE_NLC_DIMMING_CONTROL_V_1_0, &dic_version,
                               sizeof(element_offset), &element_offset, 0, NULL);
}

/*************** Energy Monitor ****************/
mesh_model_info_t enm_sensor_server;
mesh_model_info_t enm_sensor_setup_server;

static sensor_db_t enm_sensor;

static int32_t enm_sensor_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                      void *pargs)
{
    switch (type)
    {
    case SENSOR_SERVER_GET:
        // sensor_server_get_t *pdata = pargs;
        break;
    case SENSOR_SERVER_GET_COLUMN:
        // sensor_server_get_column_t *pdata = pargs;
        break;
    case SENSOR_SERVER_GET_SERIES:
        // sensor_server_get_series_t *pdata = pargs;
        break;
    case SENSOR_SERVER_SET_CADENCE:
        // sensor_server_set_cadence_t *pdata = pargs;
        break;
    case SENSOR_SERVER_SET_SETTING:
        // sensor_server_set_setting_t *pdata = pargs;
        break;
    case SENSOR_SERVER_COMPARE_CADENCE:
        // sensor_server_compare_cadence_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

void enm_models_init(uint8_t element_index)
{
    enm_sensor_server.model_data_cb = enm_sensor_server_data;
    enm_sensor_server.corresponding_present = 1;
    enm_sensor_server.corresponding_group_id = 0;
    enm_sensor_setup_server.model_data_cb = enm_sensor_server_data;
    enm_sensor_setup_server.corresponding_present = 1;
    enm_sensor_setup_server.corresponding_group_id = 0;
    enm_sensor_setup_server.format = 0;
    enm_sensor_setup_server.extended_item_count = 1;
    enm_sensor_setup_server.pmodel_extended_info = &enm_sensor_server;

    sensor_server_reg(element_index, &enm_sensor_server);
    sensor_setup_server_reg(element_index, &enm_sensor_setup_server);

    // motion sensed
    enm_sensor.descriptor.property_id = MODEL_PROPERTY_PRECISE_TOTAL_DEVICE_ENERGY_USE;
    enm_sensor.descriptor.positive_tolerance = 100;
    enm_sensor.descriptor.negative_tolerance = 100;
    enm_sensor.descriptor.sampling_function = SENSOR_SAMPLING_INSTANTANEOUS;
    enm_sensor.descriptor.measurement_period = 10;
    enm_sensor.descriptor.update_interval = 60;
    enm_sensor.sensor_raw_data_len = 3;
    enm_sensor.num_settings = 1;
    enm_sensor.settings = NULL;
    enm_sensor.cadence = NULL;
    enm_sensor.pub_count = 0;

    sensor_server_set_db(&enm_sensor_server, &enm_sensor, 1);
    sensor_setup_server_set_db(&enm_sensor_setup_server, &enm_sensor, 1);

    // add enm profile to compo data page2
    mesh_profile_version_t enm_version = {1, 0, 0};
    uint8_t element_offset = element_index;
    compo_data_page2_entry_add(MESH_PROFILE_NLC_ENERGY_MONITOR_V_1_0, &enm_version,
                               sizeof(element_offset), &element_offset, 0, NULL);
}

/*************** Occupancy Sensor ****************/
mesh_model_info_t ocs_sensor_server;
mesh_model_info_t ocs_sensor_setup_server;

uint8_t ocs_motion_threshold;
static sensor_setting_t ocs_setting;

static sensor_db_t ocs_sensors[4];

static int32_t ocs_sensor_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                      void *pargs)
{
    switch (type)
    {
    case SENSOR_SERVER_GET:
        // sensor_server_get_t *pdata = pargs;
        break;
    case SENSOR_SERVER_GET_COLUMN:
        // sensor_server_get_column_t *pdata = pargs;
        break;
    case SENSOR_SERVER_GET_SERIES:
        // sensor_server_get_series_t *pdata = pargs;
        break;
    case SENSOR_SERVER_SET_CADENCE:
        // sensor_server_set_cadence_t *pdata = pargs;
        break;
    case SENSOR_SERVER_SET_SETTING:
        // sensor_server_set_setting_t *pdata = pargs;
        break;
    case SENSOR_SERVER_COMPARE_CADENCE:
        // sensor_server_compare_cadence_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

void ocs_models_init(uint8_t element_index, osc_device_property_t ocs_device_property)
{
    ocs_sensor_server.model_data_cb = ocs_sensor_server_data;
    ocs_sensor_server.corresponding_present = 1;
    ocs_sensor_server.corresponding_group_id = 0;
    ocs_sensor_setup_server.model_data_cb = ocs_sensor_server_data;
    ocs_sensor_setup_server.corresponding_present = 1;
    ocs_sensor_setup_server.corresponding_group_id = 0;
    ocs_sensor_setup_server.format = 0;
    ocs_sensor_setup_server.extended_item_count = 1;
    ocs_sensor_setup_server.pmodel_extended_info = &ocs_sensor_server;

    sensor_server_reg(element_index, &ocs_sensor_server);
    sensor_setup_server_reg(element_index, &ocs_sensor_setup_server);

    // motion threshold settings
    ocs_setting.setting_property_id = MODEL_PROPERTY_MOTION_THRESHOLD;
    ocs_setting.setting_access = SENSOR_SETTING_ACCESS_READ_WRITE;
    ocs_setting.setting_raw_len = 1;
    ocs_setting.setting_raw = &ocs_motion_threshold;

    // motion sensed
    ocs_sensors[0].descriptor.property_id = MODEL_PROPERTY_MOTION_SENSED;
    ocs_sensors[0].descriptor.positive_tolerance = 100;
    ocs_sensors[0].descriptor.negative_tolerance = 100;
    ocs_sensors[0].descriptor.sampling_function = SENSOR_SAMPLING_INSTANTANEOUS;
    ocs_sensors[0].descriptor.measurement_period = 10;
    ocs_sensors[0].descriptor.update_interval = 60;
    ocs_sensors[0].sensor_raw_data_len = 3;
    ocs_sensors[0].num_settings = 1;
    ocs_sensors[0].settings = &ocs_setting;
    ocs_sensors[0].cadence = NULL;
    ocs_sensors[0].pub_count = 0;

    // time since motion sensed
    ocs_sensors[1].descriptor.property_id = MODEL_PROPERTY_TIME_SINCE_MOTION_SENSED;
    ocs_sensors[1].descriptor.positive_tolerance = 100;
    ocs_sensors[1].descriptor.negative_tolerance = 100;
    ocs_sensors[1].descriptor.sampling_function = SENSOR_SAMPLING_INSTANTANEOUS;
    ocs_sensors[1].descriptor.measurement_period = 10;
    ocs_sensors[1].descriptor.update_interval = 60;
    ocs_sensors[1].sensor_raw_data_len = 3;
    ocs_sensors[1].num_settings = 1;
    ocs_sensors[1].settings = &ocs_setting;
    ocs_sensors[1].cadence = NULL;
    ocs_sensors[1].pub_count = 0;

    // people count
    ocs_sensors[2].descriptor.property_id = MODEL_PROPERTY_PEOPLE_COUNT;
    ocs_sensors[2].descriptor.positive_tolerance = 100;
    ocs_sensors[2].descriptor.negative_tolerance = 100;
    ocs_sensors[2].descriptor.sampling_function = SENSOR_SAMPLING_INSTANTANEOUS;
    ocs_sensors[2].descriptor.measurement_period = 10;
    ocs_sensors[2].descriptor.update_interval = 60;
    ocs_sensors[2].sensor_raw_data_len = 3;
    ocs_sensors[2].num_settings = 0;
    ocs_sensors[2].settings = NULL;
    ocs_sensors[2].cadence = NULL;
    ocs_sensors[2].pub_count = 0;

    // presence detected
    ocs_sensors[3].descriptor.property_id = MODEL_PROPERTY_PRESENCE_DETECTED;
    ocs_sensors[3].descriptor.positive_tolerance = 100;
    ocs_sensors[3].descriptor.negative_tolerance = 100;
    ocs_sensors[3].descriptor.sampling_function = SENSOR_SAMPLING_INSTANTANEOUS;
    ocs_sensors[3].descriptor.measurement_period = 10;
    ocs_sensors[3].descriptor.update_interval = 60;
    ocs_sensors[3].sensor_raw_data_len = 3;
    ocs_sensors[3].num_settings = 1;
    ocs_sensors[3].settings = &ocs_setting;
    ocs_sensors[3].cadence = NULL;
    ocs_sensors[3].pub_count = 0;

    if (ocs_device_property == OCS_DEVICE_PROPERTY_MOTION_SENSED)
    {
        sensor_server_set_db(&ocs_sensor_server, &ocs_sensors[0], 2);
        sensor_setup_server_set_db(&ocs_sensor_setup_server, &ocs_sensors[0], 2);
    }
    else if (ocs_device_property == OCS_DEVICE_PROPERTY_PEOPLE_COUNT)
    {
        sensor_server_set_db(&ocs_sensor_server, &ocs_sensors[2], 1);
        sensor_setup_server_set_db(&ocs_sensor_setup_server, &ocs_sensors[2], 1);
    }
    else if (ocs_device_property == OCS_DEVICE_PROPERTY_PRESENCE_DETECTED)
    {
        sensor_server_set_db(&ocs_sensor_server, &ocs_sensors[3], 1);
        sensor_setup_server_set_db(&ocs_sensor_setup_server, &ocs_sensors[3], 1);
    }

    // add ocs profile to compo data page2
    mesh_profile_version_t ocs_version = {1, 0, 0};
    uint8_t element_offset = element_index;
    compo_data_page2_entry_add(MESH_PROFILE_NLC_OCCUPANCY_SENSOR_V_1_0, &ocs_version, 1,
                               &element_offset, 0, NULL);
}

/*************** Basic Lightness Controller ****************/
mesh_model_info_t blc_generic_goo_server;
mesh_model_info_t blc_generic_gl_server;
mesh_model_info_t blc_generic_gpoo_server;
mesh_model_info_t blc_generic_gpoos_server;
mesh_model_info_t blc_light_lc_server;
mesh_model_info_t blc_light_lcs_server;
mesh_model_info_t blc_light_ll_server;
mesh_model_info_t blc_light_lls_server;
mesh_model_info_t blc_light_lctl_server;
mesh_model_info_t blc_light_lctls_server;
mesh_model_info_t blc_light_lctlt_server;
mesh_model_info_t blc_light_hsl_server;
mesh_model_info_t blc_light_hslh_server;
mesh_model_info_t blc_light_hslsa_server;
mesh_model_info_t blc_light_hslse_server;
mesh_model_info_t blc_scene_server;
mesh_model_info_t blc_scene_setup_server;


typedef struct
{
    uint16_t lightness;
    uint16_t lightness_linear;
    uint16_t temperature;
    uint16_t delta_uv;
    uint16_t hue;
    uint16_t saturation;
} blc_scene_state_t;
static blc_scene_state_t blc_scene_states[8];
static scene_storage_memory_t blc_scene_storage_memory[] =
{
    {0, &blc_scene_states[0]},
    {1, &blc_scene_states[1]},
    {2, &blc_scene_states[2]},
    {3, &blc_scene_states[3]},
    {4, &blc_scene_states[4]},
    {5, &blc_scene_states[5]},
    {6, &blc_scene_states[6]},
    {7, &blc_scene_states[7]}
};

static int32_t blc_generic_on_off_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                              void *pargs)
{
    UNUSED(pmodel_info);
    switch (type)
    {
    case GENERIC_ON_OFF_SERVER_GET:
        // generic_on_off_server_get_t *pdata = pargs;
        break;
    case GENERIC_ON_OFF_SERVER_GET_DEFAULT_TRANSITION_TIME:
        // generic_on_off_server_get_default_transition_time_t *pdata = pargs;
        break;
    case GENERIC_ON_OFF_SERVER_SET:
        // generic_on_off_server_set_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

static int32_t blc_generic_level_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                             void *pargs)
{
    switch (type)
    {
    case GENERIC_LEVEL_SERVER_GET:
        // generic_level_server_get_t *pdata = pargs;
        break;
    case GENERIC_LEVEL_SERVER_GET_DEFAULT_TRANSITION_TIME:
        // generic_level_server_get_default_transition_time_t *pdata = pargs;
        break;
    case GENERIC_LEVEL_SERVER_SET:
        // generic_level_server_set_t *pdata = pargs;
        break;
    case GENERIC_LEVEL_SERVER_SET_MOVE:
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

static int32_t blc_generic_power_on_off_server_data(const mesh_model_info_p pmodel_info,
                                                    uint32_t type,
                                                    void *pargs)
{
    switch (type)
    {
    case GENERIC_POWER_ON_OFF_SERVER_GET:
        // generic_power_on_off_server_get_t *pdata = pargs;
        break;
    case GENERIC_POWER_ON_OFF_SERVER_SET:
        // generic_power_on_off_server_set_t *pdata = pargs;
        break;
    }

    return MODEL_SUCCESS;
}

static int32_t blc_light_lc_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                        void *pargs)
{
    switch (type)
    {
    case LIGHT_LC_SERVER_GET_MODE:
        // light_lc_server_get_mode_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_GET_OM:
        // light_lc_server_get_om_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_GET_LIGHT_ON_OFF:
        // light_lc_server_get_light_on_off_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_GET_PROPERTY:
        // light_lc_server_get_property_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_GET_DEFAULT_TRANSITION_TIME:
        // light_lc_server_get_default_transition_time_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_GET_SM_TRANSITION_TIME:
        // light_lc_server_get_sm_transition_time_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_SET_MODE:
        // light_lc_server_set_mode_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_SET_OM:
        // light_lc_server_set_om_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_SET_LIGHT_ON_OFF:
        // light_lc_server_set_light_on_off_t *pdata = pargs;
        break;
    case LIGHT_LC_SERVER_SET_PROPERTY:
        // light_lc_server_set_property_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

static int32_t blc_light_lightness_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                               void *pargs)
{
    switch (type)
    {
    case LIGHT_LIGHTNESS_SERVER_GET:
        // light_lightness_server_get_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_GET_LINEAR:
        // light_lightness_server_get_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_GET_DEFAULT:
        // light_lightness_server_get_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_GET_LAST:
        // light_lightness_server_get_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_GET_RANGE:
        // light_lightness_server_get_range_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_GET_DEFAULT_TRANSITION_TIME:
        // light_lightness_server_get_default_transition_time_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_SET:
        // light_lightness_server_set_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_SET_LINEAR:
        // light_lightness_server_set_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_SET_LAST:
        // light_lightness_server_set_last_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_SET_DEFAULT:
        // light_lightness_server_set_default_t *pdata = pargs;
        break;
    case LIGHT_LIGHTNESS_SERVER_SET_RANGE:
        // light_lightness_server_set_range_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

static int32_t blc_light_ctl_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                         void *pargs)
{
    switch (type)
    {
    case LIGHT_CTL_SERVER_GET:
        // light_ctl_server_get_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_GET_DEFAULT:
        // light_ctl_server_get_default_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_GET_TEMPERATURE:
        // light_ctl_server_get_temperature_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_GET_TEMPERATURE_RANGE:
        // light_ctl_server_get_temperature_range_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_GET_DEFAULT_TRANSITION_TIME:
        // light_ctl_server_get_default_transition_time_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_SET:
        // light_ctl_server_set_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_SET_TEMPERATURE:
        // light_ctl_server_set_temperature_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_SET_DEFAULT:
        // light_ctl_server_set_default_t *pdata = pargs;
        break;
    case LIGHT_CTL_SERVER_SET_TEMPERATURE_RANGE:
        // light_ctl_server_set_temperature_range_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

static int32_t blc_light_hsl_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                         void *pargs)
{
    switch (type)
    {
    case LIGHT_HSL_SERVER_GET:
        // light_hsl_server_get_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_GET_HUE:
        // light_hsl_server_get_hue_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_GET_SATURATION:
        // light_hsl_server_get_saturation_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_GET_DEFAULT:
        // light_hsl_server_get_default_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_GET_RANGE:
        // light_hsl_server_get_range_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_GET_DEFAULT_TRANSITION_TIME:
        // light_hsl_server_get_default_transition_time_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_SET:
        // light_hsl_server_set_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_SET_HUE:
        // light_hsl_server_set_hue_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_SET_SATURATION:
        // light_hsl_server_set_saturation_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_SET_DEFAULT:
        // light_hsl_server_set_default_t *pdata = pargs;
        break;
    case LIGHT_HSL_SERVER_SET_RANGE:
        // light_hsl_server_set_range_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

static int32_t blc_scene_server_data(const mesh_model_info_p pmodel_info, uint32_t type,
                                     void *pargs)
{
    switch (type)
    {
    case SCENE_SERVER_GET:
        // scene_server_get_t *pdata = pargs;
        break;
    case SCENE_SERVER_GET_REGISTER_STATUS:
        // scene_server_get_register_status_t *pdata = pargs;
        break;
    case SCENE_SERVER_GET_DEFAULT_TRANSITION_TIME:
        // scene_server_get_default_transition_time_t *pdata = pargs;
        break;
    case SCENE_SERVER_STORE:
        // scene_server_store_t *pdata = pargs;
        break;
    case SCENE_SERVER_RECALL:
        // scene_server_recall_t *pdata = pargs;
        break;
    case SCENE_SERVER_DELETE:
        // scene_server_delete_t *pdata = pargs;
        break;
    default:
        break;
    }

    return MODEL_SUCCESS;
}

void blc_models_init(uint8_t element_index)
{
    blc_generic_goo_server.model_data_cb = blc_generic_on_off_server_data;
    blc_generic_gl_server.model_data_cb = blc_generic_level_server_data;
    blc_generic_gpoo_server.model_data_cb = blc_generic_power_on_off_server_data;
    blc_generic_gpoos_server.model_data_cb = blc_generic_power_on_off_server_data;
    blc_generic_gpoos_server.format = 0;
    blc_generic_gpoos_server.extended_item_count = 1;
    blc_generic_gpoos_server.pmodel_extended_info = &blc_generic_gpoo_server;
    generic_on_off_server_reg(element_index, &blc_generic_goo_server);
    generic_level_server_reg(element_index, &blc_generic_gl_server);
    generic_power_on_off_server_reg(element_index, &blc_generic_gpoo_server);
    generic_power_on_off_setup_server_reg(element_index, &blc_generic_gpoos_server);

    blc_light_lc_server.model_data_cb = blc_light_lc_server_data;
    blc_light_lc_server.corresponding_present = 1;
    blc_light_lc_server.corresponding_group_id = 0;
    blc_light_lcs_server.model_data_cb = blc_light_lc_server_data;
    blc_light_lcs_server.corresponding_present = 1;
    blc_light_lcs_server.corresponding_group_id = 0;
    blc_light_lcs_server.format = 0;
    blc_light_lcs_server.extended_item_count = 1;
    blc_light_lcs_server.pmodel_extended_info = &blc_light_lc_server;
    light_lc_server_reg(element_index, &blc_light_lc_server);
    light_lc_setup_server_reg(element_index, &blc_light_lcs_server);

    blc_light_ll_server.model_data_cb = blc_light_lightness_server_data;
    blc_light_ll_server.corresponding_present = 1;
    blc_light_ll_server.corresponding_group_id = 1;
    blc_light_lls_server.model_data_cb = blc_light_lightness_server_data;
    blc_light_lls_server.corresponding_present = 1;
    blc_light_lls_server.corresponding_group_id = 1;
    blc_light_lls_server.format = 0;
    blc_light_lls_server.extended_item_count = 1;
    blc_light_lls_server.pmodel_extended_info = &blc_light_ll_server;
    light_lightness_server_reg(element_index, &blc_light_ll_server);
    light_lightness_setup_server_reg(element_index, &blc_light_lls_server);

    blc_light_lctl_server.model_data_cb = blc_light_ctl_server_data;
    blc_light_lctl_server.corresponding_present = 1;
    blc_light_lctl_server.corresponding_group_id = 2;
    blc_light_lctls_server.model_data_cb = blc_light_ctl_server_data;
    blc_light_lctls_server.corresponding_present = 1;
    blc_light_lctls_server.corresponding_group_id = 2;
    blc_light_lctls_server.format = 0;
    blc_light_lctls_server.extended_item_count = 1;
    blc_light_lctls_server.pmodel_extended_info = &blc_light_lctl_server;
    blc_light_lctlt_server.model_data_cb = blc_light_ctl_server_data;
    blc_light_lctlt_server.corresponding_present = 1;
    blc_light_lctlt_server.corresponding_group_id = 2;
    blc_light_lctlt_server.format = 0;
    blc_light_lctlt_server.extended_item_count = 1;
    blc_light_lctlt_server.pmodel_extended_info = &blc_light_lctl_server;
    light_ctl_server_reg(element_index + 1, &blc_light_lctl_server);
    light_ctl_setup_server_reg(element_index + 1, &blc_light_lctls_server);
    light_ctl_temperature_server_reg(element_index + 1, &blc_light_lctlt_server);

    blc_light_hsl_server.model_data_cb = blc_light_hsl_server_data;
    blc_light_hsl_server.corresponding_present = 1;
    blc_light_hsl_server.corresponding_group_id = 3;
    blc_light_hslh_server.model_data_cb = blc_light_hsl_server_data;
    blc_light_hslh_server.corresponding_present = 1;
    blc_light_hslh_server.corresponding_group_id = 3;
    blc_light_hslh_server.format = 0;
    blc_light_hslh_server.extended_item_count = 1;
    blc_light_hslh_server.pmodel_extended_info = &blc_light_hsl_server;
    blc_light_hslsa_server.model_data_cb = blc_light_hsl_server_data;
    blc_light_hslsa_server.corresponding_present = 1;
    blc_light_hslsa_server.corresponding_group_id = 3;
    blc_light_hslsa_server.format = 0;
    blc_light_hslsa_server.extended_item_count = 1;
    blc_light_hslsa_server.pmodel_extended_info = &blc_light_hsl_server;
    blc_light_hslse_server.model_data_cb = blc_light_hsl_server_data;
    blc_light_hslse_server.corresponding_present = 1;
    blc_light_hslse_server.corresponding_group_id = 3;
    blc_light_hslse_server.format = 0;
    blc_light_hslse_server.extended_item_count = 1;
    blc_light_hslse_server.pmodel_extended_info = &blc_light_hsl_server;
    light_hsl_server_reg(element_index + 1, &blc_light_hsl_server);
    light_hsl_hue_server_reg(element_index + 1, &blc_light_hslh_server);
    light_hsl_saturation_server_reg(element_index + 1, &blc_light_hslsa_server);
    light_hsl_setup_server_reg(element_index + 1, &blc_light_hslse_server);

    blc_scene_server.model_data_cb = blc_scene_server_data;
    blc_scene_server.corresponding_present = 1;
    blc_scene_server.corresponding_group_id = 4;
    blc_scene_setup_server.model_data_cb = blc_scene_server_data;
    blc_scene_setup_server.corresponding_present = 1;
    blc_scene_setup_server.corresponding_group_id = 4;
    blc_scene_setup_server.format = 0;
    blc_scene_setup_server.extended_item_count = 1;
    blc_scene_setup_server.pmodel_extended_info = &blc_scene_server;
    scene_server_reg(element_index, &blc_scene_server);
    scene_setup_server_reg(element_index, &blc_scene_setup_server);
    scene_server_set_storage_memory(&blc_scene_server, blc_scene_storage_memory,
                                    sizeof(blc_scene_storage_memory) / sizeof(scene_storage_memory_t));
    scene_setup_server_set_storage_memory(&blc_scene_setup_server, blc_scene_storage_memory,
                                          sizeof(blc_scene_storage_memory) / sizeof(scene_storage_memory_t));

    // add blc profile to compo data page2
    mesh_profile_version_t blc_version = {1, 0, 0};
    uint8_t element_offset[2] = {element_index, element_index + 1};
    compo_data_page2_entry_add(MESH_PROFILE_NLC_BASIC_LIGHTNESS_CONTROLLER_V_1_0, &blc_version,
                               sizeof(element_offset), element_offset, 1, NULL);
}
