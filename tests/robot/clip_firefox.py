# clip_firefox.py <extension.xpi> <folder for pictures> <button|address>…: as clip.mjs, in a Firefox of its own.
import json, os, shutil, socket, subprocess, sys, tempfile, time
extension, out, *pages = sys.argv[1:]
profile = tempfile.mkdtemp(prefix='clip-')
with socket.socket() as s: s.bind(('127.0.0.1', 0)); port = s.getsockname()[1]
open(profile + '/user.js', 'w').write(f'user_pref("marionette.port", {port});\nuser_pref("extensions.webextensions.remote", false);\nuser_pref("browser.shell.checkDefaultBrowser", false);\nuser_pref("datareporting.policy.dataSubmissionEnabled", false);\nuser_pref("toolkit.telemetry.reportingpolicy.firstRun", false);\n')
firefox = subprocess.Popen(['firefox', '--headless', '--no-remote', '--marionette', '--width', '1200', '--height', '900', '--profile', profile, 'about:blank'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env={**os.environ, 'MOZ_REMOTE_ALLOW_SYSTEM_ACCESS': '1'})
last = 0
def read():
    n = b''
    while not n.endswith(b':'): n += conn.recv(1) or sys.exit('FAILED Firefox is gone')
    data = b''
    while len(data) < int(n[:-1]): data += conn.recv(int(n[:-1]) - len(data))
    return json.loads(data)
def do(what, **args):
    global last
    last += 1
    text = json.dumps([0, last, what, args]).encode()
    conn.sendall(b'%d:%s' % (len(text), text))
    _, _, error, result = read()
    if error: raise RuntimeError(error['message'])
    return result
def chrome(code, *args):
    do('Marionette:SetContext', value='chrome')
    try: return do('WebDriver:ExecuteScript', script=code, args=list(args))['value']
    finally: do('Marionette:SetContext', value='content')
POPUP = 'const b = [...window.document.querySelectorAll("browser")].find(b => b.currentURI?.spec.includes("/popup/build/")); const d = b?.contentDocument; '
def until(code, what, *args, seconds=25):
    for _ in range(seconds * 5):
        v = chrome(POPUP + code, *args)
        if v: return v
        time.sleep(.2)
    raise RuntimeError('never: ' + what + '\n' + str(chrome(POPUP + 'return d?.body?.innerText ?? [...window.document.querySelectorAll("browser")].map(b => b.currentURI?.spec).join()')))
try:
    for _ in range(100):
        try: conn = socket.create_connection(('127.0.0.1', port)); break
        except OSError: time.sleep(.2)
    read()
    do('WebDriver:NewSession', capabilities={})
    id = do('Addon:Install', path=extension, temporary=True)['value']
    for i, entry in enumerate(pages):
        button, url = entry.split('|')
        button = button.replace('_', ' ')
        do('WebDriver:Navigate', url=url)
        if 'selection' in button: do('WebDriver:ExecuteScript', script='getSelection().selectAllChildren(document.querySelector("p"))', args=[])
        chrome('const { ExtensionParent } = ChromeUtils.importESModule("resource://gre/modules/ExtensionParent.sys.mjs"); ExtensionParent.apiManager.global.browserActionFor(WebExtensionPolicy.getByID(arguments[0]).extension).openPopup(window);', id)
        until('return [...(d?.querySelectorAll("a") ?? [])].some(a => a.innerText.trim().startsWith(arguments[0]))', button, button)
        chrome(POPUP + '[...d.querySelectorAll("a")].find(a => a.innerText.trim().startsWith(arguments[0])).click()', button)
        until('const a = [...d.querySelectorAll("a,button")].find(a => /^confirm$/i.test(a.innerText.trim())); a?.click(); return !!a', 'the preview')
        print(button + ': ' + until('return /success[^\\n]*|created[^\\n]*|error[^\\n]*/i.exec(d.body.innerText)?.[0]', 'the answer', seconds=50), flush=True)
        chrome('window.document.querySelectorAll("panel").forEach(p => p.hidePopup?.())')
except Exception as e: print('FAILED', e); bad = True
else: bad = False
firefox.terminate(); firefox.wait(20); shutil.rmtree(profile, ignore_errors=True)
sys.exit(bad)
