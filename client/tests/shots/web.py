"""The browser half of the guide's screenshots (run.sh): the sign-in page,
then approving the code the editor shows, as a new person would.

  SITE        the server's web address (default http://127.0.0.1:5000)
  OUT, WORK   from run.sh
  VERIFY_CMD  a shell command that marks the new account's email as
              confirmed (the local server only logs the email it would send)
  CHROME      a Chrome or Chromium binary (default: Playwright's own)
"""
import json
import os
import subprocess
import time

from playwright.sync_api import sync_playwright

SITE = os.environ.get("SITE", "http://127.0.0.1:5000")
OUT = os.environ["OUT"]
WORK = os.environ["WORK"]
EMAIL = "sam@example.com"
PASSWORD = "skyhop-guide-2026"
SIZE = {"width": 1280, "height": 860}


def log(text):
    print("[shots web] " + text, flush=True)


with sync_playwright() as p:
    chrome = os.environ.get("CHROME")
    browser = p.chromium.launch(executable_path=chrome) if chrome else p.chromium.launch()

    # The account exists already (made here through the API); the person
    # signs in on the page Godot opens, as a new teammate would.
    setup = browser.new_page(viewport=SIZE)
    setup.goto(SITE + "/app")
    r = setup.request.post(SITE + "/api/auth/register", data={"email": EMAIL, "password": PASSWORD, "name": "Sam"}, headers={"X-YHDE": "1"})
    log("register: %d" % r.status)
    if os.environ.get("VERIFY_CMD"):
        subprocess.run(os.environ["VERIFY_CMD"], shell=True, check=True, capture_output=True)
    setup.close()

    device = os.path.join(WORK, "device.json")
    for _ in range(900):
        if os.path.exists(device):
            break
        time.sleep(0.2)
    ask = json.load(open(device))
    page = browser.new_page(viewport=SIZE)
    page.goto(ask["url"])
    page.wait_for_selector("#email")
    got_it = page.get_by_role("button", name="Got it")
    if got_it.count() > 0:
        got_it.first.click()
    time.sleep(0.8)
    page.screenshot(path=os.path.join(OUT, "web-signin.png"))
    log("saved web-signin")
    page.fill("#email", EMAIL)
    page.fill("#password", PASSWORD)
    page.locator("form").get_by_role("button", name="Sign in", exact=True).click()
    page.wait_for_selector("text=Sign in to YHDE in Godot?")
    time.sleep(1.0)
    page.screenshot(path=os.path.join(OUT, "web-approve.png"))
    log("saved web-approve (%s)" % ask["code"])
    page.get_by_role("button", name="Allow", exact=True).click()
    page.wait_for_selector("text=Godot is signed in")
    time.sleep(0.6)
    page.screenshot(path=os.path.join(OUT, "web-approved.png"))
    log("saved web-approved")
    browser.close()
