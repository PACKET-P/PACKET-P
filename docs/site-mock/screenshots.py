# Screenshots of the site mock (docs/SITE-PLAN.md). Needs Playwright and a Chromium; the mock served on :8001.
#   uv run --no-project --with playwright==1.47.0 python3 -I screenshots.py OUT_DIR CHROMIUM_PATH
import sys
from playwright.sync_api import sync_playwright
out, chrome = sys.argv[1], sys.argv[2]
base = "http://127.0.0.1:8001/"
with sync_playwright() as p:
	b = p.chromium.launch(executable_path=chrome)
	pg = b.new_page(viewport={"width": 1280, "height": 900})
	pg.on("pageerror", lambda e: print("pageerror", str(e)[:200]))
	pg.goto(base); pg.wait_for_timeout(2000); pg.screenshot(path=out + "/bs_home.png", full_page=True)
	pg.goto(base + "support/index.html"); pg.wait_for_timeout(1000); pg.screenshot(path=out + "/bs_support.png")
	pg.goto(base + "flash/index.html"); pg.wait_for_timeout(2500)
	pg.get_by_role("button", name="I Understand, Continue").click(timeout=3000); pg.wait_for_timeout(500)
	pg.screenshot(path=out + "/bs_flash.png")
	pg.set_viewport_size({"width": 1280, "height": 760})
	pg.goto(base + "codeplug/index.html"); pg.wait_for_timeout(2500)
	for _ in range(4):
		pg.get_by_role("button", name="Add").first.click(); pg.wait_for_timeout(200)
	pg.screenshot(path=out + "/bs_editor.png")
	pg.locator("summary", has_text="Save").click(); pg.wait_for_timeout(300)
	pg.screenshot(path=out + "/bs_editor_menu.png", clip={"x": 0, "y": 0, "width": 900, "height": 420})
	pg.locator("summary", has_text="Save").click()
	pg.locator("table.grid tbody tr").first.locator(".grid-open button, .grid-open").first.click(); pg.wait_for_timeout(500)
	pg.screenshot(path=out + "/bs_editor_form.png", full_page=True)
	b.close()
