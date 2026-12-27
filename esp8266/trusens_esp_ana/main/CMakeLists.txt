set(COMPONENT_SRCS "app_main.c" "cc_uart.c" "fw_store.c" "updater.c" "wifi.c" "reset_log.c" "sensor.c" "srvlink.c" "remote.c" "schedule.c" "pair.c")
set(COMPONENT_ADD_INCLUDEDIRS ".")
set(COMPONENT_EMBED_TXTFILES ota_pub.pem)
register_component()
