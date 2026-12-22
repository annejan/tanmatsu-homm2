# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-2.0-or-later
idf_component_register(
	SRCS
		"main.c"
	PRIV_REQUIRES
		esp_app_format
		fatfs
		nvs_flash
		badge-bsp
		pax-gfx
		fheroes2
		tpk_sdlog
		tpk_crashlog
	INCLUDE_DIRS
		"."
)
if(FH2_RELEASE)
	target_compile_definitions(${COMPONENT_LIB} PRIVATE FH2_RELEASE=1)
endif()
