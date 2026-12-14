if(CONFIG_ARCS_HAL_FLASH_IF)
    listenai_library_named(arcs_hal_flash_if)

    listenai_compile_definitions(
        CFG_FLASH_IF=1
    )

    if(CONFIG_ARCS_HAL_FLASH_IF_AUTO_PROTECT)
        listenai_compile_definitions(
            CFG_FLASH_IF_AUTO_PROTECT=1
        )
        # Expose flash_if_protect.h to direct-write users (ota.c, memdump.c).
        listenai_include_directories(
            ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()

    listenai_library_sources(
        flash_if.c
    )

    if(CONFIG_ARCS_HAL_FLASH_IF_AUTO_PROTECT)
        listenai_library_sources(
            flash_if_protect.c
            spi_nor/flash_if_spi_nor_en25qx64a.c
            spi_nor/flash_if_spi_nor_en25qx128a.c
            spi_nor/flash_if_spi_nor_py25q128ha.c
            spi_nor/flash_if_spi_nor_zb25vq128d.c
        )
    endif()

endif()
