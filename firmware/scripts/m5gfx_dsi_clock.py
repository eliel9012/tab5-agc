# M5GFX 0.2.23 sets the DSI PHY clock source by hand, which breaks on some
# Tab5 panel revisions. Upstream later zero-initialises the bus config and
# lets IDF pick the default. Apply the same change to the installed copy.
from pathlib import Path
Import("env")  # noqa: F821
p = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env["PIOENV"] / "M5GFX/src/lgfx/v1/platforms/esp32p4/Bus_DSI.cpp"
if p.exists():
    s = p.read_text()
    decl = "esp_lcd_dsi_bus_config_t bus_config;"
    line = "    bus_config.phy_clk_src = static_cast<typeof(bus_config.phy_clk_src)>(MIPI_DSI_PHY_CLK_SRC_DEFAULT);\n"
    if decl in s:
        s = s.replace(decl, "esp_lcd_dsi_bus_config_t bus_config = {};").replace(line, "")
        p.write_text(s)
        print("[hub] M5GFX DSI clock init patched")
