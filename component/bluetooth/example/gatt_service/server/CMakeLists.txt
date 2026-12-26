##########################################################################################
## * This part defines public part of the component
## * Public part will be used as global build configures for all component

set(public_includes)                #public include directories, NOTE: relative path is OK
set(public_definitions)             #public definitions
set(public_libraries)               #public libraries(files), NOTE: linked with whole-archive options

#----------------------------------------#
# Component public part, user config begin

# Component public part, user config end
#----------------------------------------#

#WARNING: Fixed section, DO NOT change!
ameba_global_include(${public_includes})
ameba_global_define(${public_definitions})
ameba_global_library(${public_libraries}) #default: whole-archived

##########################################################################################
## * This part defines private part of the component
## * Private part is used to build target of current component
## * NOTE: The build API guarantees the global build configures(mentioned above)
## *       applied to the target automatically. So if any configure was already added
## *       to public above, it's unnecessary to add again below.

#NOTE: User defined section, add your private build configures here
# You may use if-else condition to set these predefined variable
# They are only for ameba_add_internal_library/ameba_add_external_app_library/ameba_add_external_soc_library
set(private_sources)                 #private source files, NOTE: relative path is OK
set(private_includes)                #private include directories, NOTE: relative path is OK
set(private_definitions)             #private definitions
set(private_compile_options)         #private compile_options

#------------------------------#
# Component private part, user config begin

ameba_list_append(private_sources
	rtk_bas.c
	rtk_dis.c
	rtk_gls.c
	rtk_hids_kb.c
	rtk_hrs.c
	rtk_hts.c
	rtk_lns.c
	rtk_rscs.c
	rtk_cscs.c
	rtk_ias.c
	rtk_long_uuid_service.c
	rtk_simple_ble_service.c
	rtk_cte_service.c
	rtk_scan_param_srv.c
	rtk_hids_gamepad.c
	rtk_hids_iso.c
	rtk_tps.c
	rtk_lls.c
	rtk_ipss.c
	rtk_ots.c
	rtk_ras.c
)

if(CONFIG_BT_HAS_CS)
	ameba_list_append(private_sources
		rtk_ras.c
	)
endif()

ameba_list_append(private_includes
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# Component private part, user config end
#------------------------------#

#WARNING: Select right API based on your component's release/not-release/standalone

###NOTE: For open-source component, always build from source
ameba_add_internal_library(ble_gatt_server
    p_SOURCES
        ${private_sources}
    p_INCLUDES
        ${private_includes}
    p_DEFINITIONS
        ${private_definitions}
    p_COMPILE_OPTIONS
        ${private_compile_options}
)
##########################################################################################