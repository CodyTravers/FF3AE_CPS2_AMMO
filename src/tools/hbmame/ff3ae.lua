-- license:GPL_2.0
---------------------------------------------------------------------------
--   ff3ae.lua: a small HBMAME with the CPS-2 driver (cps2.cpp + cps2_v.cpp, which #include cps2mis.cpp,
--   cps2plus.cpp and cps2t.cpp) and the CPS-1 driver it borrows gfx_cps1 from; driver filter src/hbmame/ff3ae.flt. Copied into scripts/target/hbmame/ by
--   tools/hbmame/build_hbmame.sh. make TARGET=hbmame SUBTARGET=ff3ae
---------------------------------------------------------------------------

CPUS["M680X0"] = true
CPUS["Z80"] = true
CPUS["DSP16"] = true -- qsound
CPUS["PIC16C5X"] = true -- cps1.cpp (the CPS-2 driver uses its gfx_cps1 layouts)

SOUNDS["QSOUND"] = true
SOUNDS["OKIM6295"] = true
SOUNDS["MSM5205"] = true
SOUNDS["SAMPLES"] = true
SOUNDS["YM2151"] = true

MACHINES["EEPROMDEV"] = true
MACHINES["GEN_LATCH"] = true
MACHINES["TIMEKPR"] = true
MACHINES["Z80DAISY"] = true
MACHINES["BANKDEV"] = true
MACHINES["TTL74157"] = true
MACHINES["UPD4701"] = true

function linkProjects_hbmame_ff3ae(_target, _subtarget)
	links {
		"capcom",
	}
end

function createProjects_hbmame_ff3ae(_target, _subtarget)
	createHBMAMEProjects(_target, _subtarget, "capcom")
	files {
		MAME_DIR .. "src/hbmame/drivers/cps2.cpp",
		MAME_DIR .. "src/hbmame/drivers/cps2_v.cpp",
		MAME_DIR .. "src/hbmame/drivers/cps1.cpp",      -- gfx_cps1 (the tile layouts both drivers share)
		MAME_DIR .. "src/hbmame/drivers/cps1_v.cpp",
		MAME_DIR .. "src/hbmame/drivers/cps1mis.cpp",
		MAME_DIR .. "src/mame/capcom/kabuki.cpp",
	}
end

function createHBMAMEProjects(_target, _subtarget, _name)
	project (_name)
	targetsubdir(_target .."_" .. _subtarget)
	kind (LIBTYPE)
	uuid (os.uuid("drv-" .. _target .."_" .. _subtarget .. "_" .._name))
	precompiledheaders()

	includedirs {
		MAME_DIR .. "src/osd",
		MAME_DIR .. "src/emu",
		MAME_DIR .. "src/devices",
		MAME_DIR .. "src/hbmame/includes",
		MAME_DIR .. "src/hbmame",
		MAME_DIR .. "src/mame",
		MAME_DIR .. "src/mame/shared",
		MAME_DIR .. "src/lib",
		MAME_DIR .. "src/lib/util",
		MAME_DIR .. "3rdparty",
		MAME_DIR .. "3rdparty/zlib",
		GEN_DIR  .. "mame/layout",
		GEN_DIR  .. "hbmame/layout",
	}
	includedirs {
		ext_includedir("flac"),
	}
end
