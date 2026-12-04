"""Optional browser DOM QA using completed *real backend records* injected offline.

No HTTP, flight, Webots or SITL. Playwright/Chromium optional. Real guide API
is separately exercised by test_guide_demo.py over loopback using urllib.
"""
import json
import re
import sys
from pathlib import Path
from playwright.sync_api import sync_playwright
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from demo.guide_demo import perform, PRESETS, SCENARIOS
OUT=ROOT/'demo/results/guide_acceptance'
HTML=(ROOT/'demo/frontend/guide.html').read_text()
HTML=re.sub(r'<link rel="stylesheet" href="/guide\.css">','',HTML)
HTML=re.sub(r'<script src="/guide\.js" defer></script>','',HTML)
CSS=(ROOT/'demo/frontend/guide.css').read_text()
JS=(ROOT/'demo/frontend/guide.js').read_text()
SUCCESS=perform('GO TO WAYPOINT ALPHA')
FAILURE=perform('GO TO WAYPOINT ALPHA','critical_missing')


def setup(page):
    page.set_content(HTML,wait_until='load')
    page.add_style_tag(content=CSS)
    page.evaluate('''(data) => {
        window.__demoResults = data;
        window.__demoRunCount = 0;
        window.fetch = async (url, options = {}) => {
          const ok = (body) => ({ ok:true, status:200, json:async()=>body });
          if (url === '/api/guide/presets') return ok({presets:data.presets,scenarios:data.scenarios});
          if (url === '/api/guide/runs') return ok({runs: data.history.slice().reverse()});
          if (url.startsWith('/api/guide/runs/')) return ok(data.results.find(x => x.id === url.split('/').at(-1)));
          if (url === '/api/guide/run') {
             const args=JSON.parse(options.body);
             const r=args.scenario==='critical_missing' ? data.results[1] : data.results[0];
             data.history.push({id:r.id,command:r.command,scenario:r.scenario,status:r.status,created_at:r.created_at});
             window.__demoRunCount++;
             return ok(r);
          }
          return {ok:false,status:404,json:async()=>({error:'Unexpected request '+url})};
        };
      }''',dict(results=[SUCCESS,FAILURE],history=[],presets=[dict(label=a,command=b) for a,b in PRESETS],scenarios=SCENARIOS))
    page.add_script_tag(content=JS)
    page.wait_for_function("() => document.querySelector('#scenario').options.length >= 6",timeout=5000)


def main():
    OUT.mkdir(parents=True,exist_ok=True)
    with sync_playwright() as p:
        browser=p.chromium.launch(executable_path='/usr/bin/chromium',headless=True,args=['--no-sandbox'])
        page=browser.new_page(viewport={'width':1450,'height':940},device_scale_factor=1)
        errors=[];page.on('pageerror',lambda e:errors.append(str(e)))
        setup(page)
        page.locator('#run-btn').click()
        page.wait_for_function("() => document.querySelector('#metric-result').textContent === 'SUCCESS'",timeout=12000)
        assert page.locator('.layer').count()==5
        assert page.locator('.layer.revealed').count()==1
        page.locator('#play-steps').click()
        page.wait_for_function("() => document.querySelectorAll('.layer.revealed').length===5",timeout=8000)
        assert page.locator('#route-view svg').count()==1
        assert page.locator('#signal-list .signal').count()>=7
        page.locator('#inspect-select').select_option('5')
        assert 'ASSESSED' in page.locator('#inspector-code').inner_text()
        page.screenshot(path=str(OUT/'guide_desktop.png'),full_page=True)
        page.locator('#lang').click()
        assert 'ಸ್ಟುಡಿಯೋ' in page.locator('h1').inner_text()
        page.locator('#scenario').select_option('critical_missing')
        page.locator('#run-btn').click()
        page.wait_for_function("() => document.querySelector('#metric-result').textContent === 'REJECTED'",timeout=12000)
        assert page.locator('#history button').count()==2
        mobile=browser.new_page(viewport={'width':390,'height':844},device_scale_factor=1)
        setup(mobile)
        mobile.locator('#run-btn').click()
        mobile.wait_for_function("() => document.querySelector('#metric-result').textContent === 'SUCCESS'",timeout=12000)
        mobile.screenshot(path=str(OUT/'guide_mobile.png'),full_page=True)
        assert not errors, errors
        print(json.dumps(dict(desktop_pass=True,mobile_pass=True,kannada_toggle_pass=True,failure_case_pass=True,
                              browser_js_errors=errors,network_used=False,
                              evidence='actual archived-backend records injected into browser, API HTTP separately tested',
                              screenshots=['guide_desktop.png','guide_mobile.png']),indent=2))
        browser.close()
if __name__=='__main__':main()
