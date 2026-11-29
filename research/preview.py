"""Build a self-contained preview with explicit demo and absence-of-data cases."""
from pathlib import Path
import json

root = Path(__file__).resolve().parent
page = (root.parent / "firmware/monitor/main/index.html").read_text(encoding="utf-8")
fixtures = json.loads((root / "results/replay.json").read_text())
threshold = json.loads((root / "results/metrics.json").read_text())["threshold"]
normal, warning = [2 if item["score"] >= threshold else 1 for item in fixtures]
preview = """
<section>
  <h2>Offline demonstration</h2>
  <label for="scenario">Scenario</label>
  <select id="scenario">
    <option>Recorded comparison ECG</option><option>Recorded AF ECG</option>
    <option>Simulated emergency</option><option>Signal unavailable</option>
    <option>Radio outage</option><option>Reconnected with delayed history</option>
  </select>
</section>
<script>
const conditions = [STATUS_NORMAL, STATUS_WARNING, 3, 0, 1, 1];
window.fetch = async url => {
  const scenario = document.querySelector('#scenario').selectedIndex;
  const condition = conditions[scenario];
  const row = {id:1, name:'Demo Patient', address:'12 Sample Street', reference:'PHC-001',
    seen:true, live:true, link_age:scenario===4?12000:300, age:scenario===4?12000:300,
    condition, reason:condition, source:scenario===2?3:scenario===1?2:1};
  return {ok:true, json:async()=>[row], text:async()=>scenario===5?
    'header\\n1,3,2,2000,8500,8600,3,3,2,1,200,0,0,1,3' : 'header'};
};
</script>
""".replace("STATUS_NORMAL", str(normal)).replace("STATUS_WARNING", str(warning))
page = page.replace('<section id="roster">', preview + '<section id="roster">')
page = page.replace('<a id="download" href="/history.csv" download>Download radio and condition log</a>', '')
(root / "results/dashboard-preview.html").write_text(page, encoding="utf-8")
