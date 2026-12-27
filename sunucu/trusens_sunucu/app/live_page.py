"""Yerel agdaki deneme ekrani (test_server.py /canli ile ayni)."""
LIVE_HTML = """<!DOCTYPE html>
<html lang="tr"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Trusens canli</title>
<style>
 body{font-family:system-ui,sans-serif;margin:24px;background:#f6f7f9;color:#222}
 h1{font-size:20px;margin:0 0 4px} .alt{color:#666;font-size:13px;margin-bottom:16px}
 .kartlar{display:grid;grid-template-columns:repeat(auto-fill,minmax(140px,1fr));gap:12px}
 .k{background:#fff;border-radius:10px;padding:14px;box-shadow:0 1px 3px #0002}
 .k b{display:block;font-size:28px;margin-top:4px} .k span{color:#666;font-size:13px}
 .eski{opacity:.45}
</style></head><body>
<h1>Trusens SensorPod</h1><div class="alt" id="durum">bekleniyor...</div>
<div id="cihazlar"></div>
<script>
const ad={aqi:['AQI',''],temp:['Sicaklik','\\u00b0C'],hum:['Nem','%'],voc:['VOC',''],
          pm1:['PM1','\\u00b5g/m\\u00b3'],pm25:['PM2.5','\\u00b5g/m\\u00b3'],pm10:['PM10','\\u00b5g/m\\u00b3']};
async function yenile(){
  try{
    const r=await fetch('/trusens/canli.json',{cache:'no-store'}); const j=await r.json();
    let h='';
    for(const id in j){
      const d=j[id], yas=Math.round(d._yas);
      h+='<h3>'+id+' <small>(paket '+d.n+', '+yas+' sn once)</small></h3><div class="kartlar'+(yas>10?' eski':'')+'">';
      for(const f in ad){ h+='<div class="k"><span>'+ad[f][0]+'</span><b>'+d[f]+' <small>'+ad[f][1]+'</small></b></div>'; }
      h+='</div>';
    }
    document.getElementById('cihazlar').innerHTML=h||'<p>Henuz veri yok.</p>';
    document.getElementById('durum').textContent='guncellendi '+new Date().toLocaleTimeString();
  }catch(e){ document.getElementById('durum').textContent='sunucuya ulasilamiyor'; }
}
yenile(); setInterval(yenile,1000);
</script></body></html>
"""
