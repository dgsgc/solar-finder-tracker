#pragma once
// Web UI: SFT, Solar Finder & Tracker. Snapshot based: the page polls /status (JSON) and reloads /snap.jpg,
// so no request ever blocks the finder loop. The target's brackets are drawn in the browser.
// Look: the astro tools' shared design (dgsgc.github.io/design/suite.css) with SFT's orange as the accent. Dark, or a
// red night view (Settings), remembered on that phone.
// Layout (22 Dec 2026): one thing at a time. The main screen is the picture, a headline, a sentence and one button.
// First-time setup is a screen a step; which one shows follows the finder's state (screen()). Everything else is behind
// the icon at the top right. Every screen is a <section id="v-NAME">; the opened ones are in the address (#mount), so
// the phone's Back button works. Stop is always on screen while the finder runs. Parts the hardware doesn't have
// (status "hw") are hidden. Moon and planets: the switch is only in the design until they work.
// Work on it on the Mac without the board: solar-finder/tools/page_preview.py.

static const char PAGE_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>SFT · Solar Finder &amp; Tracker</title>
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'%3E%3Cg fill='none' stroke='%23f2802e' stroke-width='2.6' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M3 10V5a2 2 0 0 1 2-2h5M22 3h5a2 2 0 0 1 2 2v5M29 22v5a2 2 0 0 1-2 2h-5M10 29H5a2 2 0 0 1-2-2v-5'/%3E%3Ccircle cx='16' cy='16' r='4.5'/%3E%3Cpath stroke-width='2' d='M16 7.5v1.5M16 23v1.5M7.5 16h1.5M23 16h1.5M10 10l1 1M21 21l1 1M22 10l-1 1M11 21l-1 1'/%3E%3C/g%3E%3C/svg%3E">
<script>var T0='dark';try{T0=localStorage.getItem('sfTheme')=='night'?'night':'dark'}catch(e){}document.documentElement.dataset.theme=T0</script>
<style>
:root{color-scheme:dark;--bg:#0f1216;--panel:#171b21;--panel-2:#1d2229;--field:#12161b;--line:#2a3038;--text:#e6e9ee;--text-2:#a9b2bf;--muted:#8a94a3;
 --accent:#f2802e;--on-accent:#1a0c02;--sel:rgba(242,128,46,.14);--ok:#4fb06d;--warn:#f0a530;--alert:#ef6a62;
 --font:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
:root[data-theme=night]{--bg:#000;--panel:#140504;--panel-2:#220806;--field:#0c0302;--line:#43110c;--text:#ee5545;--text-2:#c9402f;--muted:#a8362b;
 --accent:#d93a2b;--on-accent:#000;--sel:rgba(217,58,43,.2);--ok:#ee5545;--warn:#ee5545;--alert:#ee5545}
/* Night: the picture goes red too */
:root[data-theme=night] .view::after{content:"";position:absolute;inset:0;background:#d0281a;mix-blend-mode:multiply;pointer-events:none}
:root[data-theme=night] .sw::after{background:#000}:root[data-theme=night] .check input:checked::after{border-color:#000}
*{box-sizing:border-box}[hidden]{display:none!important}
html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--bg);color:var(--text);font:16px/1.45 var(--font);-webkit-tap-highlight-color:transparent}
button,input,select{font:inherit;color:inherit}
button{cursor:pointer;background:none;border:0;padding:0}
:focus-visible{outline:2px solid var(--accent);outline-offset:3px}
h1,h2,p{margin:0}
svg{display:block}
#app{min-height:100dvh;max-width:520px;margin:0 auto;padding:max(8px,env(safe-area-inset-top)) max(16px,env(safe-area-inset-right)) max(16px,env(safe-area-inset-bottom)) max(16px,env(safe-area-inset-left));display:flex;flex-direction:column}
/* header */
header{display:flex;align-items:center;height:48px;gap:10px;flex:none}
.brand{display:flex;align-items:center;gap:9px;font-size:17px;font-weight:700;letter-spacing:.04em;color:var(--accent)}
.brand svg{width:23px;height:23px}
header h1{font-size:18px;font-weight:650}
.icon{width:44px;height:44px;margin:0 -10px 0 auto;display:grid;place-items:center;color:var(--text-2);border-radius:10px}
.icon.back{margin:0 0 0 -12px}.icon svg{width:24px;height:24px}
/* the view */
.view{position:relative;border-radius:14px;overflow:hidden;background:#000;aspect-ratio:4/3;flex:none;width:100%}
.view canvas{width:100%;height:100%;display:block}
.view .tag{position:absolute;left:14px;top:12px;font-size:13px;font-weight:600;color:#c3cad3}
.view .zoom{position:absolute;right:4px;top:-1px;min-height:44px;padding:0 10px;font-size:13px;font-weight:600;color:#c3cad3}
.view .inset{position:absolute;right:10px;bottom:10px;width:112px;border-radius:9px;overflow:hidden;border:1px solid #59626e;background:#000;text-align:left}
.view .inset canvas{height:75px}.view .inset span{display:block;padding:3px 8px 4px;font-size:11.5px;white-space:nowrap;font-weight:600;color:#c3cad3;background:#15191f}
.view.cam{aspect-ratio:3/2}
.view.flood .tag,.view.flood .zoom{color:#3f4752}
/* status */
.status{padding:18px 2px 4px;min-height:112px}
.status h2{font-size:30px;line-height:1.12;font-weight:750;letter-spacing:-.015em;text-wrap:balance}
.status p{margin-top:7px;color:var(--text-2);font-size:16px;max-width:42ch;text-wrap:pretty}
.ok h2{color:var(--ok)}.warn h2{color:var(--warn)}.bad h2{color:var(--alert)}
.track{height:4px;border-radius:2px;background:var(--panel-2);margin-top:14px;overflow:hidden}
.track i{display:block;height:100%;border-radius:2px;background:var(--accent);transition:width .5s}
/* buttons */
.actions{margin-top:auto;padding-top:16px;display:grid;gap:10px}
.btn{min-height:50px;border-radius:12px;font-size:17px;font-weight:650;padding:0 18px;width:100%;border:1px solid var(--line);background:var(--panel)}
.btn.main{min-height:58px;background:var(--accent);border-color:var(--accent);color:var(--on-accent);font-size:18px}
.btn.stop{min-height:58px;background:none;border:2px solid var(--alert);color:var(--alert);font-size:18px}
.btn.quiet{border-color:transparent;background:none;color:var(--text-2)}
.btn:disabled{opacity:.42;cursor:default}
.two{display:grid;grid-template-columns:1fr 1fr;gap:10px}
/* rows */
.rows{background:var(--panel);border-radius:14px;overflow:hidden}
.rows+.rows,.cap+.rows{margin-top:0}
.cap{font-size:14px;font-weight:650;color:var(--text-2);margin:22px 4px 8px}
.row{display:flex;align-items:center;gap:12px;width:100%;min-height:54px;padding:9px 14px;text-align:left}
.row+.row{box-shadow:inset 0 1px 0 var(--line)}
.row>div{flex:1;min-width:0}.row b{font-weight:600;display:block}.row small{display:block;font-size:14px;color:var(--muted);line-height:1.35;margin-top:1px}
.row .val{color:var(--text-2);flex:none;font-size:15px}
.row .chev{width:18px;height:18px;color:var(--muted);flex:none}
.row .lead{width:26px;height:26px;color:var(--text-2);flex:none}
.row.danger b{color:var(--alert)}
.row select,.row input[type=text],.row input[type=number]{background:var(--field);border:1px solid var(--line);border-radius:8px;min-height:40px;padding:0 10px;max-width:150px}
.row input[type=number]{width:84px}
.mini{min-height:40px;padding:0 14px;border-radius:9px;border:1px solid var(--line);font-size:15px;font-weight:600;flex:none}
.sw{appearance:none;width:50px;height:30px;border-radius:15px;background:var(--line);position:relative;flex:none;margin:0;cursor:pointer;transition:background .15s}
.sw::after{content:"";position:absolute;left:3px;top:3px;width:24px;height:24px;border-radius:50%;background:#fff;transition:transform .15s}
.sw:checked{background:var(--ok)}.sw:checked::after{transform:translateX(20px)}
/* setup */
.steps{display:grid;grid-auto-flow:column;grid-auto-columns:1fr;gap:6px;margin:6px 0 26px}
.steps i{height:4px;border-radius:2px;background:var(--panel-2)}.steps i.on{background:var(--accent)}
.lead-in h2{font-size:28px;line-height:1.15;font-weight:750;letter-spacing:-.015em;text-wrap:balance}
.lead-in p{margin:9px 0 22px;color:var(--text-2);max-width:42ch;text-wrap:pretty}
.pick{display:flex;gap:16px;align-items:center;width:100%;text-align:left;background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:18px 16px;margin-bottom:12px}
.pick svg{width:34px;height:34px;color:var(--accent);flex:none}.pick b{font-size:18px;display:block}.pick small{font-size:15px;color:var(--text-2)}
.check{display:flex;gap:14px;align-items:flex-start;background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:16px;margin-bottom:12px;cursor:pointer}
.check input{appearance:none;width:28px;height:28px;border:2px solid var(--muted);border-radius:8px;flex:none;margin:1px 0 0;display:grid;place-items:center}
.check input:checked{background:var(--ok);border-color:var(--ok)}
.check input:checked::after{content:"";width:7px;height:13px;border:solid #fff;border-width:0 3px 3px 0;transform:rotate(43deg) translate(-1px,-2px)}
.check b{display:block;font-size:17px}.check small{font-size:15px;color:var(--text-2);display:block}
.field{display:block;font-weight:600}.field input{display:block;width:100%;margin-top:8px;min-height:52px;border-radius:12px;border:1px solid var(--line);background:var(--field);padding:0 14px;font-size:17px}
.done{list-style:none;margin:18px 0 0;padding:0;display:grid;gap:11px}
.done li{display:flex;gap:11px;align-items:center;color:var(--muted)}.done li.y,.done li.n{color:var(--text)}
.done svg{width:22px;height:22px;flex:none}.done li.y svg{color:var(--ok)}.done li.n svg{color:var(--accent)}
/* framing */
.pad{display:grid;grid-template-columns:repeat(3,64px);grid-template-rows:repeat(3,56px);gap:6px;justify-content:center;margin:14px 0 4px}
.pad button{background:var(--panel);border:1px solid var(--line);border-radius:12px;display:grid;place-items:center}
.pad button:active{background:var(--sel)}.pad svg{width:24px;height:24px}
.pad .n{grid-area:1/2}.pad .w{grid-area:2/1}.pad .e{grid-area:2/3}.pad .s{grid-area:3/2}.pad .c{grid-area:2/2;font-size:14px;font-weight:600;color:var(--text-2)}
.note{font-size:14px;color:var(--muted);text-align:center}
.auto{display:flex;align-items:center;gap:12px;padding:6px 2px;cursor:pointer}.auto>div{flex:1}.auto b{font-weight:600}.auto small{display:block;color:var(--muted);font-size:14px}
.body,.side{display:flex;flex-direction:column;flex:1}
@media (prefers-reduced-motion:reduce){*{transition:none!important}}
/* the real page */
section{display:flex;flex-direction:column;flex:1}
.view.cam{aspect-ratio:4/3}.view.cam #cv,.view.cam .zoom{display:none}
#subw{position:absolute;right:10px;bottom:10px;width:112px;border-radius:9px;overflow:hidden;border:1px solid #59626e;background:#000}
#subw canvas{width:100%;height:auto;display:block}#subw span{display:block;padding:3px 8px 4px;font-size:11.5px;white-space:nowrap;font-weight:600;color:#c3cad3;background:#15191f}
.view.cam #subw{inset:0;width:auto;border:0;border-radius:0}.view.cam #subw canvas{width:100%;height:100%;object-fit:contain}.view.cam #subw span{display:none}
.lost .view{opacity:.45}
.msg{border-radius:10px;padding:10px 14px;margin:4px 0 8px;font-size:15px;background:var(--panel-2)}.msg.bad{border:1px solid var(--alert)}
.msg .mini{margin:8px 8px 0 0}
.todo{margin:14px 0 0;padding:14px 16px 14px 36px;background:var(--panel);border-radius:14px}.todo svg{display:inline;width:20px;height:20px;vertical-align:-4px}.todo li+li{margin-top:6px}
.safe{padding-left:20px;margin:0 0 18px;color:var(--text-2)}.safe li+li{margin-top:9px}.safe b{color:var(--text)}
.seg{display:grid;grid-auto-flow:column;grid-auto-columns:1fr;background:var(--panel);border-radius:10px;padding:3px;margin:12px 0}
.seg button{min-height:42px;border-radius:8px;font-size:15px;font-weight:600;color:var(--muted)}.seg button[aria-pressed=true]{background:var(--panel-2);color:var(--text);box-shadow:inset 0 0 0 1px var(--line)}
.pad button:disabled{opacity:.4}
.rows{display:grid;gap:1px;background:var(--line)}.rows .row{background:var(--panel)}.rows .row+.row{box-shadow:none}
.row input[type=password]{background:var(--field);border:1px solid var(--line);border-radius:8px;min-height:40px;padding:0 10px;width:150px}
.row input:disabled{opacity:.45}
select{color:var(--text)}
#log{font:12.5px/1.5 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;white-space:pre-wrap;overflow-wrap:anywhere;background:var(--panel);border-radius:14px;padding:12px 14px;max-height:52vh;overflow:auto}
#info{font-size:14px;color:var(--muted);margin:12px 4px;overflow-wrap:anywhere}
#oled{width:100%;max-width:340px;background:#000;border-radius:10px;image-rendering:pixelated;display:block;margin:10px auto}
#runbar{position:sticky;bottom:0;display:flex;align-items:center;gap:12px;background:var(--panel-2);border:1px solid var(--line);border-radius:14px;padding:8px 8px 8px 16px;margin-top:18px;font-weight:600}
#runbar span{flex:1}#runbar button{min-height:46px;padding:0 24px;border:2px solid var(--alert);color:var(--alert);border-radius:10px;font-weight:650}
.big{font-size:52px;font-weight:750;text-align:center;font-variant-numeric:tabular-nums;margin-top:10px}
#v-frame .actions{grid-auto-flow:column;grid-auto-columns:1fr}#v-frame .btn{min-height:54px}
@media (max-height:760px) and (max-width:899px){#v-frame .view{aspect-ratio:5/2}#v-frame #cv{object-fit:cover}#v-frame .pad{grid-template-rows:repeat(3,44px);margin:10px 0 0}#v-frame .seg{margin:8px 0}#v-frame .actions{padding-top:8px}#v-frame~#runbar{margin-top:10px}}
@media (min-width:900px){#app.wide{max-width:1060px}
 #app.wide .body{display:grid;grid-template-columns:minmax(0,1.25fr) minmax(320px,.9fr);gap:0 40px;margin-top:6px;align-items:start}#app.wide .side{height:100%}#app.wide .status{padding-top:4px}#app.wide .steps{margin-bottom:16px}}
</style></head><body><div id="app">
<div class="msg bad" id="lost" role="status" hidden></div><div class="msg" id="tap" role="status" hidden></div><div class="msg bad" id="hot" hidden></div>
<div class="msg" id="apnote" hidden><b>The finder is on <span class="apnet"></span>.</b> Put your phone back on <span class="apnet"></span>, then open <b>http://sft.local</b> (or <b>http://<span id="apip"></span></b>). Its own SolarFinder WiFi turns off in <b id="apcd">30</b> s.<br><button class="mini" onclick="apOffBtn()">Turn it off now</button><button class="mini" onclick="apKeepBtn()">Keep it on</button></div>
<section id="v-safety" hidden><header><div class="brand"><svg viewBox="0 0 32 32" aria-hidden="true"><g fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 10V5a2 2 0 0 1 2-2h5M22 3h5a2 2 0 0 1 2 2v5M29 22v5a2 2 0 0 1-2 2h-5M10 29H5a2 2 0 0 1-2-2v-5"/><circle cx="16" cy="16" r="4.5"/><path stroke-width="2" d="M16 7.5v1.5M16 23v1.5M7.5 16h1.5M23 16h1.5M10 10l1 1M21 21l1 1M22 10l-1 1M11 21l-1 1"/></g></svg>SFT</div></header><div class="lead-in" style="margin-top:14px"><h2>Solar safety</h2>
<p><b>Never look at the Sun</b> with your eyes, or through any telescope, finder, binoculars or camera viewfinder, without a proper solar filter. <b>Even a moment can blind you permanently.</b></p></div>
<ul class="safe"><li>Use only <b>certified solar filters</b> (ISO 12312-2 for viewing, or a full-aperture solar film or glass filter made for your scope). Never use the screw-in eyepiece "sun filters" sold with some scopes: they can crack.</li>
<li>Fit the filters on your main scope <b>and</b> on this finder <b>before</b> pointing at the Sun. Check them for scratches or pinholes every time.</li>
<li>Cap or filter any other finder on the scope.</li>
<li>The mount moves by itself. Keep clear, and never leave it pointing at the Sun with children or others nearby unsupervised.</li></ul>
<div class="actions"><button class="btn main" onclick="safeOk()">I understand</button><p class="note">Shown each time the finder is switched on.</p></div></section>
<section id="v-use" hidden><header><div class="brand"><svg viewBox="0 0 32 32" aria-hidden="true"><g fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 10V5a2 2 0 0 1 2-2h5M22 3h5a2 2 0 0 1 2 2v5M29 22v5a2 2 0 0 1-2 2h-5M10 29H5a2 2 0 0 1-2-2v-5"/><circle cx="16" cy="16" r="4.5"/><path stroke-width="2" d="M16 7.5v1.5M16 23v1.5M7.5 16h1.5M23 16h1.5M10 10l1 1M21 21l1 1M22 10l-1 1M11 21l-1 1"/></g></svg>SFT</div></header><div class="lead-in" style="margin-top:34px"><h2>Let’s set up your Solar Finder</h2><p>It takes about five minutes, and you only do it once. How do you look at the Sun?</p></div>
<button class="pick" onclick="useSet(0)"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 8h3l2-3h6l2 3h3v11H4zM12 10a3.2 3.2 0 1 0 0 6.4 3.2 3.2 0 0 0 0-6.4z" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/></svg><div><b>With a camera</b><small>ASIAIR, a PC or another controller</small></div></button>
<button class="pick" onclick="useSet(1)"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12zM12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6z" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/></svg><div><b>With an eyepiece</b><small>You centre it by eye the first time</small></div></button></section>
<section id="v-wifi" hidden><header><button class="icon back" onclick="setupBack()" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><button class="icon" onclick="go('settings')" aria-label="Settings"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h9M17 7h3M4 17h3M11 17h9M15 4.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4zM9 14.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4z" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button></header><div class="steps" role="img" aria-label="Step 1 of 5"><i class=on></i><i></i><i></i><i></i><i></i></div><div class="lead-in"><h2>Which WiFi is your mount on?</h2><p>At home, your home WiFi. In the field, the hotspot of your ASIAIR or rig.</p></div><div id="wlist"></div>
<div class="actions"><button class="btn quiet" id="wagain" onclick="wifiScan()">Search again</button><button class="btn quiet" onclick="go('mount')">Set it by hand</button></div></section>
<section id="v-pass" hidden><header><button class="icon back" onclick="setupBack()" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><button class="icon" onclick="go('settings')" aria-label="Settings"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h9M17 7h3M4 17h3M11 17h9M15 4.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4zM9 14.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4z" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button></header><div class="steps" role="img" aria-label="Step 1 of 5"><i class=on></i><i></i><i></i><i></i><i></i></div><div class="lead-in"><h2 id="pname"></h2><p>Type its password. It stays on the finder.</p></div>
<form onsubmit="savePass(event)" id="pform" style="display:flex;flex-direction:column;flex:1"><label class="field">Password<input type="password" id="wpass" maxlength="64" autocomplete="off"></label>
<div class="actions"><button class="btn main">Join</button></div></form></section>
<section id="v-found" hidden><header><button class="icon back" onclick="setupBack()" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><button class="icon" onclick="go('settings')" aria-label="Settings"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h9M17 7h3M4 17h3M11 17h9M15 4.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4zM9 14.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4z" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button></header><div class="steps" role="img" aria-label="Step 2 of 5"><i class=on></i><i class=on></i><i></i><i></i><i></i></div><div class="lead-in"><h2 id="mth"></h2><p id="mtp"></p></div><div class="rows" id="mtok"><div class="row"><div><b id="mtn"></b><small id="mta"></small></div><span style="color:var(--ok);width:24px"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM8 12.3l2.8 2.8L16.3 9.5" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></span></div></div><div id="mlist"></div>
<div class="actions"><button class="btn main" id="mtgo" onclick="mtGo()"></button><button class="btn quiet" onclick="go('wifi')">Change WiFi</button><button class="btn quiet" onclick="go('mount')">Set it by hand</button></div></section>
<section id="v-filters" hidden><header><button class="icon back" onclick="go('')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1></h1></header><div id="fsteps"><div class="steps" role="img" aria-label="Step 3 of 5"><i class=on></i><i class=on></i><i class=on></i><i></i><i></i></div></div><div class="lead-in"><h2>Fit both solar filters</h2><p>The next step turns your scope to the Sun.</p></div>
<label class="check"><input type="checkbox" id="f1" onchange="fchk()"><div><b>Film in the finder’s cap</b><small>No pinholes, scratches or loose edges</small></div></label>
<label class="check"><input type="checkbox" id="f2" onchange="fchk()"><div><b>Solar filter on the main scope</b><small>Over the front, and secure</small></div></label>
<div class="actions"><button class="btn main" id="fgo" onclick="filtersOk()" disabled>Both are fitted</button><p class="note">Asked once a day.</p></div></section>
<section id="v-night" hidden><header><button class="icon back" onclick="go('')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1></h1></header><div class="lead-in"><h2>Take both solar filters off</h2><p>The mount turns to <span id="ntgt"></span> next. Keep the scope away from the Sun until both filters are back on.</p></div>
<label class="check"><input type="checkbox" id="n1" onchange="nchk()"><div><b>Clear cap on the finder</b><small>In place of the solar film cap</small></div></label>
<label class="check"><input type="checkbox" id="n2" onchange="nchk()"><div><b>Solar filter off the main scope</b><small>Put it somewhere safe for the day</small></div></label>
<div class="actions"><button class="btn main" id="ngo" onclick="nightOk()" disabled>Both are off</button><p class="note">It won’t go within 20° of the Sun.</p></div></section>
<section id="v-home" hidden><header><div class="brand"><svg viewBox="0 0 32 32" aria-hidden="true"><g fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 10V5a2 2 0 0 1 2-2h5M22 3h5a2 2 0 0 1 2 2v5M29 22v5a2 2 0 0 1-2 2h-5M10 29H5a2 2 0 0 1-2-2v-5"/><circle cx="16" cy="16" r="4.5"/><path stroke-width="2" d="M16 7.5v1.5M16 23v1.5M7.5 16h1.5M23 16h1.5M10 10l1 1M21 21l1 1M22 10l-1 1M11 21l-1 1"/></g></svg>SFT</div><button class="icon" onclick="go('settings')" aria-label="Settings"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h9M17 7h3M4 17h3M11 17h9M15 4.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4zM9 14.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4z" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button></header><div id="hsteps" hidden><div class="steps" role="img" aria-label="Step 5 of 5"><i class=on></i><i class=on></i><i class=on></i><i class=on></i><i class=on></i></div></div><div class="seg" id="bodyseg" role="group" aria-label="What to find" hidden><button onclick="pickBody('Sun')">Sun</button><button onclick="pickBody('Moon')">Moon</button><button onclick="pickBody('Planets')">Planets</button></div><div class="body"><div class="vslot"><div class="view" id="vw"><canvas id="cv" width="960" height="720" role="img" aria-label="Finder view"></canvas>
<div id="subw" hidden><canvas id="mcsub" width="640" height="480"></canvas><span>Main camera</span></div><span class="tag" id="vtag">Finder</span><button class="zoom" id="zoomb" onclick="zoom=zoom==1?4:1;draw()"></button></div></div>
<div class="side"><div class="status" id="stat" aria-live="polite"><h2 id="word">Connecting</h2><p id="next">Looking for the finder.</p><div class="track" id="track" hidden><i id="bar"></i></div></div><ul class="done" id="clist" hidden></ul>
<ol class="todo" id="mcdo" hidden><li><span id="mcdo1">Take a</span> <b>Preview</b> in the ASIAIR app</li><li>Press <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M8.5 4H6.5a2.5 2.5 0 0 0-2.5 2.5v11a2.5 2.5 0 0 0 2.5 2.5h11a2.5 2.5 0 0 0 2.5-2.5v-11A2.5 2.5 0 0 0 17.5 4h-2M12 2.5v11.5M8 10.5l4 4 4-4" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg> <b>Save</b></li></ol>
<div class="actions"><div class="seg" id="planetseg" role="group" aria-label="Which planet" hidden><button onclick="pickPlanet('Venus')">Venus</button><button onclick="pickPlanet('Mars')">Mars</button><button onclick="pickPlanet('Jupiter')">Jupiter</button><button onclick="pickPlanet('Saturn')">Saturn</button></div><label class="auto" id="autohint" hidden><div><b>Start by itself</b><small id="autosub"></small></div><input class="sw autosw" type="checkbox" onchange="autoSw(this)"></label>
<div class="two" id="mcask" hidden><button class="btn main" onclick="cmd('mcyes')">Yes</button><button class="btn" style="min-height:58px" onclick="cmd('mcno')">No</button></div>
<div class="two" id="mcoffer" hidden><button class="btn main" onclick="cmd('mccentre')">Centre it</button><button class="btn" style="min-height:58px" onclick="cmd('mcnothanks')">No thanks</button></div>
<button class="btn" id="mcgo" onclick="cmd('mcstart')" hidden>Check again</button><button class="btn quiet" id="mcstop" onclick="cmd('mccancel')" hidden>Skip this check</button>
<button class="btn" id="frbtn" onclick="go('frame')" hidden>Move the Sun in the picture</button><button class="btn main" id="main" onclick="mainBtn()" hidden></button></div></div></div></section>
<section id="v-done" hidden><header><div class="brand"><svg viewBox="0 0 32 32" aria-hidden="true"><g fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 10V5a2 2 0 0 1 2-2h5M22 3h5a2 2 0 0 1 2 2v5M29 22v5a2 2 0 0 1-2 2h-5M10 29H5a2 2 0 0 1-2-2v-5"/><circle cx="16" cy="16" r="4.5"/><path stroke-width="2" d="M16 7.5v1.5M16 23v1.5M7.5 16h1.5M23 16h1.5M10 10l1 1M21 21l1 1M22 10l-1 1M11 21l-1 1"/></g></svg>SFT</div><button class="icon" onclick="go('settings')" aria-label="Settings"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h9M17 7h3M4 17h3M11 17h9M15 4.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4zM9 14.8a2.2 2.2 0 1 0 0 4.4 2.2 2.2 0 0 0 0-4.4z" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button></header><div class="steps" role="img" aria-label="Step 5 of 5"><i class=on></i><i class=on></i><i class=on></i><i class=on></i><i class=on></i></div><div class="lead-in"><h2>All set</h2><p id="dnp"></p></div><div class="vslot"></div>
<div class="actions"><label class="auto" id="dauto"><div><b>Start by itself next time</b><small>Fit the filters first, then switch on the power</small></div><input class="sw autosw" type="checkbox" onchange="autoSw(this)"></label><button class="btn main" onclick="setupSeen=0;render()">Finish</button></div></section>
<section id="v-auto" hidden><header><button class="icon back" onclick="go('')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Start by itself</h1></header><div class="lead-in" style="margin-top:14px"><h2>The mount will move with nobody pressing anything</h2><p>With this on, the finder finds the Sun by itself.</p></div>
<ul class="safe"><li><b class="autowhen"></b>, and only when the Sun is at least 5° up.</li><li>Once each time the mount connects. Stop works as usual, and Stop while it waits skips it until the finder is next switched on.</li>
<li>Before you power up: <b>solar filters on both scopes</b>, nothing in the mount’s way, cables free.</li></ul>
<div class="actions"><button class="btn main" onclick="autoSet(1);go('')">I understand: turn it on</button><button class="btn quiet" onclick="go('')">Cancel</button></div></section>
<section id="v-frame" hidden><header><button class="icon back" id="frback" onclick="go('')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1 id="frh"></h1></header><div class="body"><div class="vslot"></div><div class="side"><div class="pad"><button class="n" onclick="frame(0)"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 19V5M6 11l6-6 6 6" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><button class="w" onclick="frame(2)"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M19 12H5M11 6l-6 6 6 6" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><button class="e" onclick="frame(3)"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M5 12h14M13 6l6 6-6 6" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><button class="s" onclick="frame(1)"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 5v14M6 13l6 6 6-6" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button></div><div class="seg" id="frseg" role="group" aria-label="Step"><button aria-pressed="false" onclick="frStep(1,this)">Small</button><button aria-pressed="true" onclick="frStep(3,this)">Medium</button><button aria-pressed="false" onclick="frStep(10,this)">Large</button></div>
<p class="note" id="frmsg"></p><div class="actions"><button class="btn main" id="frsave" onclick="cmd('framesave').then(()=>go(''))"></button><button class="btn quiet" id="frundo" onclick="cmd('mccancel').then(()=>go(''))">Undo</button></div></div></div></section>
<section id="v-settings" hidden><header><button class="icon back" onclick="go('')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Settings</h1></header><div><div class="rows"><label class="row" id="autorow"><div><b>Start by itself</b><small>Finds the Sun as soon as the mount connects</small></div><input class="sw autosw" type="checkbox" onchange="autoSw(this)"></label>
<label class="row"><div><b>Night view</b><small>Red, to protect your night vision</small></div><input class="sw" type="checkbox" id="night" onchange="setTheme(this.checked?'night':'dark')"></label>
</div></div>
<div><h2 class="cap">Your equipment</h2><div class="rows"><button class="row" onclick="go('mount')"><div><b>Mount and WiFi</b></div><span class=val id=mountsum></span><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
<button class="row" id="camnav" onclick="go('camera')"><div><b>Main camera</b></div><span class=val id=camsum></span><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
<button class="row" id="sndnav" onclick="go('sound')"><div><b>Sound and screen</b></div><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
<label class="row"><div><b>Using the scope with</b></div><select id="usesel" data-k="use"><option value="0">A camera</option><option value="1">An eyepiece</option></select></label>
</div></div>
<div><h2 class="cap">Help</h2><div class="rows"><button class="row" onclick="go('advanced')"><div><b>Advanced</b><small>Calibration, exposure, log and updates</small></div><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
<button class="row" id="redo" onclick="redo()"><div><b>Set up again</b><small>After changing your scope, mount or WiFi</small></div><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button></div></div>
</section>
<section id="v-mount" hidden><header><button class="icon back" onclick="go('settings')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Mount and WiFi</h1></header><div><div class="rows"><label class="row"><div><b>Moves the mount with</b></div><select data-k="drive" data-pc="drive" id="drivesel"></select></label>
<div class="row" id="linkrow"><div><b>Mount</b><small><span id="link"></span></small></div><button class="mini" onclick="cmd('pctest')">Test</button></div>
</div></div>
<p class="note" id="st4set" style="text-align:left;margin:12px 4px">Plug the finder’s ST-4 lead into the mount’s guide port. Press Start, then GoTo the Sun with the ASIAIR or handset: the finder tells you when to stop the GoTo and takes over.</p><div id="wifigrp"><h2 class="cap">WiFi</h2><div class="rows"><div class="row"><div><b><span id="wname"></span></b><small><span id="sta"></span></small></div><button class="mini" onclick="go('wifi')">Change</button></div>
<div class="row"><div><b>This page</b><small><span id="paddr"></span></small></div></div>
</div></div>
<div id="handgrp"><h2 class="cap">Only if it can’t find your mount</h2><div class="rows"><div class="row"><div><b>Look for my mount</b><small>Searches this WiFi</small></div><button class="mini" onclick="mountScan(this)">Search</button></div>
</div></div>
<div id="mlist2"></div><div id="byhand"><h2 class="cap">By hand</h2><div class="rows"><label class="row"><div><b><span id="hostl"></span></b><small><span id="hoste"></span></small></div><input type="text" data-k="ahost" data-pc="host" maxlength="39" placeholder="automatic"></label>
<label class="row"><div><b>Hidden WiFi name</b></div><input type="text" data-k="wssid" data-pc="ssid" maxlength="32" placeholder="none"></label>
<form class="row" onsubmit="savePass(event,1)"><div><b>WiFi password</b></div><input type="password" style="width:104px" id="wpass2" maxlength="64" placeholder="unchanged" autocomplete="off"><button class="mini">Save</button></form><label class="row" id="aportl"><div><b>Alpaca port</b></div><input type="number" data-k="aport" data-pc=port min="1" max="65535"></label>
<label class="row" id="adevl"><div><b>Mount device number</b><small>−1: the first one</small></div><input type="number" data-k="adev" data-pc=dev min="-1" max="99"></label>
<label class="row" id="mtypel"><div><b>Mount type</b><small><span id="mtypee"></span></small></div><select data-k="mounttype" data-pc="mountType"><option value="0">Ask the driver</option><option value="1">Alt-az</option><option value="2">Equatorial</option></select></label>
<label class="row" id="relayrow"><div><b>Astro Rig Monitor relay</b><small>Found by itself. Type off to always connect directly</small></div><input type="text" data-k="relay" maxlength="40" placeholder="automatic"></label>
</div></div>
</section>
<section id="v-camera" hidden><header><button class="icon back" onclick="go('settings')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1><span id="camh">Main camera</span></h1></header><div><div class="rows"><label class="row" id="mcautorow"><div><b>Centre it after every Find</b><small><span id="mcframed"></span></small></div><input class="sw" type="checkbox" id="mcautosw" onchange="cmd(this.checked?'mcautoon':'mcautooff')"></label>
<div class="row"><div><b>Check it now</b><small>While the finder is holding the Sun</small></div><button class="mini" id="mcagain" onclick="cmd('mcstart');go('')">Check</button></div>
<div class="row"><div><b>Set the target here</b><small>Only with the Sun centred in your main camera</small></div><button class="mini" id="tgtbtn" onclick="setTarget()">Set</button></div>
</div></div>
<div id="keyrow"><h2 class="cap">ASIAIR key</h2><div class="rows"><div class="row"><div><b><span id="keyst"></span></b><small>Your own key from the ASIAIR app. The finder can then take and save the Previews itself</small></div><button class="mini" onclick="$('keyf').click()">Upload</button></div>
<div class="row" id="keyrm"><div><b>Remove the key</b><small>You then take the Previews in the ASIAIR app</small></div><button class="mini" onclick="if(confirm('Remove the ASIAIR key? You then take the Previews in the ASIAIR app.'))airKeySend('')">Remove</button></div>
</div></div>
<input type="file" id="keyf" accept=".pem,.key,.txt" hidden onchange="airKeyUp(this)"><div id="exprow"><h2 class="cap">Sun exposure</h2><div class="rows"><div class="row"><div><b><span id="expv"></span></b><small>Learned from your last good Preview. Used when the ASIAIR app is set over 1 s</small></div><button class="mini" onclick="cmd('forgetexp')">Forget</button></div>
</div></div>
</section>
<section id="v-sound" hidden><header><button class="icon back" onclick="go('settings')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Sound and screen</h1></header><div id="voicerow"><div class="rows"><label class="row"><div><b>Voice</b><small>Says what the finder is doing</small></div><input class="sw" type="checkbox" data-k=voice ></label>
<label class="row"><div><b>Volume</b></div><input type="range" min="0" max="30" data-k="voicevol" style="width:150px;accent-color:var(--accent)"></label>
<div class="row"><div><b>Try the voice</b></div><button class="mini" onclick="cmd('say&amp;n=18')">Play</button></div>
</div></div>
<div id="scrrow"><h2 class="cap">Screen on the case</h2><div class="rows"><label class="row"><div><b>Type</b><small><span id="scr"></span></small></div><select data-k="disp"><option value="0">1.3 inch (SH1106)</option><option value="1">0.96 inch (SSD1306)</option></select></label>
<label class="row"><div><b>Upside down</b></div><input class="sw" type="checkbox" data-k=dflip ></label>
<button class="row" onclick="go('case')"><div><b>Show it here</b><small>What the case screen shows now</small></div><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
</div></div>
</section>
<section id="v-advanced" hidden><header><button class="icon back" onclick="go('settings')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Advanced</h1></header><div><h2 class="cap">Calibration</h2><div class="rows"><div class="row"><div><b>Calibrate</b><small>After changing the mount or its guide speed</small></div><button class="mini" id="calbtn" onclick="cmd('calibrate');go('')">Start</button></div>
<button class="row" id="nudgenav" onclick="go('nudge')"><div><b>Nudge the mount</b><small>Move it by hand while stopped</small></div><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
<button class="row" onclick="go('focus')"><div><b>Focus check</b><small>If the finder’s lens has been knocked</small></div><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
</div></div>
<div><h2 class="cap">Holding</h2><div class="rows"><label class="row"><div><b>Keep holding once centred</b><small>Off: stop once the Sun is centred</small></div><input class="sw" type="checkbox" data-k=hold ></label>
<label class="row"><div><b>RA only</b><small>For mounts with no Dec motor: set Dec by hand</small></div><input class="sw" type="checkbox" data-k=raonly ></label>
<label class="row"><div><b>Close enough (px)</b><small><span id="dzeq"></span></small></div><input type="number" data-k="deadzone" step="0.1" min="0.1"></label>
<label class="row"><div><b>Correction strength</b><small>0.1 gentle to 1 full</small></div><input type="number" data-k="aggr" step="0.05" min="0.1" max="1"></label>
<label class="row"><div><b>Wait after a move (ms)</b></div><input type="number" data-k="settle" step="100" min="0"></label>
<label class="row"><div><b>Dec backlash (ms)</b><small>Measured by calibration. 0: off</small></div><input type="number" data-k="decbl" step="250" min="0" max="30000"></label>
<label class="row"><div><b>Calibration distance (px)</b><small><span id="cteq"></span></small></div><input type="number" data-k="caltarget" step="0.5" min="2"></label>
</div></div>
<div><h2 class="cap">Finder camera</h2><div class="rows"><label class="row"><div><b>Exposure sets itself</b></div><input class="sw" type="checkbox" data-k=autoexp ></label>
<label class="row"><div><b>Exposure</b><small>1 to 1200, when set by hand</small></div><input type="number" data-k="aec" min="1" max="1200"></label>
<label class="row"><div><b>Gain</b><small>0 to 30, when set by hand</small></div><input type="number" data-k="gain" min="0" max="30"></label>
<label class="row"><div><b>Lens (mm)</b></div><input type="number" data-k="focal" step="0.5" min="2"></label>
<label class="row"><div><b>Picture size</b><small>Bigger holds finer but is slower. Restarts the camera</small></div><select data-k="frame" id="frsel"></select></label>
</div></div>
<div id="relay"><h2 class="cap">Relay test</h2><div class="rows"><div class="row"><div><b>RA</b><small>Each closes for 3 seconds, finder stopped</small></div><button class="mini" onclick="pulse(0)">+</button><button class="mini" onclick="pulse(1)">−</button></div>
<div class="row"><div><b>Dec</b></div><button class="mini" onclick="pulse(2)">+</button><button class="mini" onclick="pulse(3)">−</button></div>
</div></div>
<div><h2 class="cap">About</h2><div class="rows"><button class="row" onclick="go('log')"><div><b>Log</b><small>For when you need help</small></div><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>
<div class="row"><div><b>Version</b><small><span id="fw"></span></small></div><button class="mini" onclick="$('fwfile').click()">Update</button></div>
<div class="row" id="temprow"><div><b>Temperature</b></div><span class="val" id="tempv"></span></div>
</div></div>
<input type="file" id="fwfile" accept=".bin" hidden onchange="upd()"><p class="note" id="updmsg"></p></section>
<section id="v-nudge" hidden><header><button class="icon back" onclick="go('advanced')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Nudge the mount</h1></header><div class="vslot"></div><div class="pad"><button class="n" onclick="nudge(0)"><b>N</b></button><button class="w" onclick="nudge(2)"><b>E</b></button><button class="e" onclick="nudge(3)"><b>W</b></button><button class="s" onclick="nudge(1)"><b>S</b></button></div><div class="seg" role="group" aria-label="Step"><button aria-pressed="false" onclick="nStep(1,this)">1′</button><button aria-pressed="true" onclick="nStep(5,this)">5′</button><button aria-pressed="false" onclick="nStep(20,this)">20′</button><button aria-pressed="false" onclick="nStep(60,this)">60′</button></div><p class="note" id="nmsg"></p></section>
<section id="v-focus" hidden><header><button class="icon back" onclick="go('advanced')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Focus check</h1></header><div class="vslot"></div><div class="big" id="sharp">–</div><p class="note">Turn the lens slowly for the highest number. Best so far: <span id="sharpmax">0</span></p><div class="track"><i id="sharpbar"></i></div><div class="actions"><button class="btn" onclick="smax=0">Start again</button></div></section>
<section id="v-log" hidden><header><button class="icon back" onclick="go('advanced')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Log</h1></header><div id="log">–</div><div id="info"></div></section>
<section id="v-case" hidden><header><button class="icon back" onclick="go('sound')" aria-label="Back"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M15 5l-7 7 7 7" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg></button><h1>Case screen</h1></header><canvas id="oled" width="128" height="64"></canvas><p class="note">The buttons work like the button on the case.</p><div class="two" style="margin-top:14px"><button class="btn" onclick="btn(0)">Press</button><button class="btn" onclick="btn(1)">Hold</button></div></section>
<div id="runbar" hidden><span id="runt"></span><button onclick="cmd('stop')">Stop</button></div>
</div>
<script>
let st=null,subSeen=-1,busy=false,smax=0,zoom=1,lastOk=0,prevWord='',autoZ=false,actx=null,img=null,ld=null;
let nav='',setupSeen=0,mountOk=0,wifiScanned=0,wifiPick='',wifiChange=0,autoFind='',savedAt=0,frS=3,nS=5,theme=document.documentElement.dataset.theme;
const $=id=>document.getElementById(id),app=$('app'),hide=(id,h)=>{$(id).hidden=!!h;},T=(id,t)=>{const e=$(id);if(e.textContent!==t)e.textContent=t;};
const wait=ms=>new Promise(r=>setTimeout(r,ms)),esc=t=>String(t).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
// ---- Screens. Settings and the like are in the address (#mount), so the phone's Back button works; the rest follow the finder ----
function go(n){if(n=='wifi'){wifiChange=1;wifiPick='';wifiScanned=0;n='';}if(('#'+n)==(location.hash||'#'))return fromHash();location.hash=n;}
function fromHash(){nav=location.hash.slice(1);if(nav&&!$('v-'+nav)||nav=='night'&&bodySel=='Sun')nav='';if(nav=='night'){$('n1').checked=$('n2').checked=false;nchk();}if(nav=='filters'){$('f1').checked=$('f2').checked=false;fchk();}scrollTo(0,0);if(st)render();}
addEventListener('hashchange',fromHash);
function setTheme(t){theme=t;document.documentElement.dataset.theme=t;try{localStorage.setItem('sfTheme',t);}catch(e){}draw();subSeen=-1;}
// ---- Live view: the finder's picture, zoomed round the target, with the target's corner brackets ----
const seg=(o,id)=>o.parentNode.querySelectorAll('button').forEach(b=>b.setAttribute('aria-pressed',b==o));
function brackets(x,X,Y,b,col){const L=b*.42,c=b*.16;x.strokeStyle=theme=='night'?'#fff':col;x.lineWidth=Math.min(7,Math.max(3,b*.05));x.lineCap=x.lineJoin='round';
 for(const[p,q]of[[-1,-1],[1,-1],[1,1],[-1,1]]){const u=X+p*b,v=Y+q*b;x.beginPath();x.moveTo(u-p*L,v);x.lineTo(u-p*c,v);x.quadraticCurveTo(u,v,u,v-q*c);x.lineTo(u,v-q*L);x.stroke();}}
function draw(){const c=$('cv'),x=c.getContext('2d'),W=c.width,H=c.height,s=st;
 const fw=s?s.w:320,fh=s?s.h:240,vw=fw/zoom,vh=fh/zoom;let vx=0,vy=0;
 if(s&&zoom>1){vx=Math.min(Math.max(s.target.x-vw/2,0),fw-vw);vy=Math.min(Math.max(s.target.y-vh/2,0),fh-vh);}
 const k=W/vw;x.fillStyle='#000';x.fillRect(0,0,W,H);
 if(img)x.drawImage(img,vx*img.naturalWidth/fw,vy*img.naturalHeight/fh,vw*img.naturalWidth/fw,vh*img.naturalHeight/fh,0,0,W,H);
 T('zoomb',zoom>1?'Whole view':'Zoom in');if(!s)return;
 const ok=s.sun.found&&s.targetSet&&holding(s);
 brackets(x,(s.target.x+.5-vx)*k,(s.target.y+.5-vy)*k,Math.max(26,Math.max(6,s.expDiam/2)*k*1.45),ok?'#4fb06d':s.targetSet||run(s)?'#f2802e':'#8a94a3');}
let imgT=0;
// A picture that never arrives (WiFi dropped mid-way) would stop the live view for good: give up after 6 s
setInterval(()=>{if(busy&&Date.now()-imgT>6000){ld=null;busy=false;loadImg();}},2000);
function loadImg(){if(busy)return;busy=true;imgT=Date.now();const n=new Image();ld=n;
 n.onload=()=>{if(ld!==n)return;img=n;busy=false;draw();setTimeout(loadImg,60);};
 n.onerror=()=>{if(ld!==n)return;busy=false;setTimeout(loadImg,1000);};n.src='/snap.jpg?t='+Date.now();}
// The main camera's last sub, small, with brackets on its middle
function drawSub(mc){fetch('/mainsub',{cache:'no-store'}).then(r=>r.ok?r.arrayBuffer():null).then(b=>{if(!b||b.byteLength<5)return;const d=new Uint8Array(b),w=d[0]|d[1]<<8,h=d[2]|d[3]<<8;if(!w||!h)return;
 const t=document.createElement('canvas');t.width=w;t.height=h;const y=t.getContext('2d'),im=y.createImageData(w,h);
 for(let i=0;i<w*h;i++){im.data[i*4]=im.data[i*4+1]=im.data[i*4+2]=d[4+i];im.data[i*4+3]=255;}y.putImageData(im,0,0);
 const c=$('mcsub'),W=c.width=640,H=c.height=Math.round(640*h/w),x=c.getContext('2d');x.drawImage(t,0,0,W,H);
 const k=mc.w?W/mc.w:0,off=mc.r>0?Math.hypot(mc.cx*k-W/2,mc.cy*k-H/2)/(mc.r*k):9;
 brackets(x,W/2,H/2,mc.r>0?Math.min(mc.r*k*1.35,H*.36):H*.25,off<.4?'#4fb06d':'#f2802e');}).catch(()=>{});}
// ---- What the finder is doing: a headline, a sentence, a colour and how far along ----
const linkOk=s=>s.pc.link.startsWith('connected'),run=s=>s.mode!='idle'&&s.mode!='error',joined=s=>s.pc.sta.startsWith('joined');
// Mount route needs attention: a connection attempt failed (the finder connects on Find or Test)
const mountBad=s=>s.pc.drive>=1&&!linkOk(s)&&!!s.pc.err&&!run(s);
const holding=s=>s.mode=='centring'&&s.stateText.startsWith('HOLDING');
// The main camera check needs the screen (not the quiet one after a Find)
const mcBusy=s=>!!s.mc&&!s.mc.quiet&&(s.mc.st=='sub'||s.mc.st=='hold');
const mname=s=>s.pc.drive==2?'ASIAIR':s.pc.drive==3?'INDI rig':s.pc.drive==1?'PC':'mount';
const dur=t=>{const m=Math.floor(t/60);return m<60?m+' minute'+(m==1?'':'s'):Math.floor(m/60)+' h '+(m%60)+' min';};
function mcSay(s){const mc=s.mc,v=s.visual;
 if(mc.st=='hold')return[v?'Moving the scope':'Checking your camera',mc.msg,'',85];
 if(mc.ask&&v)return['Look in the eyepiece','Is the Sun in view?','warn',85];
 if(mc.ask&&(!mc.auto||mc.err))return['Look at your main camera',(mc.err?mc.err+' ':'')+'Is the Sun in its picture?','warn',85];
 if(mc.shoot)return['Checking your camera',mc.msg||'Taking a Preview.','',85];
 if(mc.ask)return[mc.step?'Searching: step '+mc.step:mc.move?'Centring: move '+mc.move:'Now your main camera',mc.step||mc.move?'The finder moved the scope. It checks the next Preview you save.':'The finder is holding the Sun. It checks each Preview you save.','warn',85];
 return['Checking your camera',mc.msg,'',85];}
// ---- The Moon and planets: chosen at the top of the home screen, always the Sun when the page opens ----
let bodySel='Sun',planet='Jupiter',nightReady=0;
const night=s=>run(s)?s.body!='Sun':bodySel!='Sun',tgt=()=>{const b=st&&run(st)?st.body:bodySel=='Planets'?planet:bodySel;return b=='Sun'||b=='Moon'?'the '+b:b;};
function pickBody(b){bodySel=b;stopped=0;clearWhy=st.stopWhy||'';zoom=1;render();}
function pickPlanet(b){planet=b;clearWhy=st.stopWhy||'';render();}
function nchk(){$('ngo').disabled=!($('n1').checked&&$('n2').checked);}
async function nightOk(){if(bodySel=='Sun')return go('');nightReady=1;try{localStorage.removeItem('sfFilter')}catch(e){}go('');try{await setField('nightmoves',1);}catch(e){}findNight();}
function findNight(){if(bodySel=='Sun')return;cmd('start&body='+(bodySel=='Planets'?planet:'moon').toLowerCase());}
let clearWhy='';
// The Sun's words, for what is being looked for; and what differs at night
function summary(){const s=st;if(!night(s))return sunSummary();
 const T1=tgt(),T0=T1[0].toUpperCase()+T1.slice(1),pl=!T1.startsWith('the '),q=x=>typeof x=='string'?x.replace(/[Tt]he Sun/g,m=>m[0]=='T'?T0:T1):x;
 if(run(s)||starting||!s.camOk||s.mode=='error'||s.capturing||s.pc.relocating||mountBad(s)){
  if(holding(s)&&!(s.holdS>=60))return['Holding the Moon','Centred. Start imaging.','ok'];
  if(s.mode=='finding'&&!(s.pc.search>0))return['Finding '+T1,'The mount is moving, then the finder sets its exposure. Keep cables clear.','',30];
  return sunSummary().map(q);}
 const w=s.stopWhy&&s.stopWhy!=clearWhy?s.stopWhy:'';
 if(/ centred: /.test(w))return[w.split(' centred: ')[0]+' is centred','Start capturing. The mount keeps tracking the stars.','ok'];
 if(w)return['Stopped',w.replace(/[.:]? Stopped\.?$/,'.'),'bad'];
 if(stopped)return['Stopped','The mount is still tracking. Put both solar filters back on before you use it on the Sun.',''];
 return['Ready for '+T1,pl?'The finder puts it in your main camera, then stops.':'The finder centres the Moon and holds it.',''];}
function sunSummary(){const s=st,pcm=s.pc.drive>=1,mc=s.mc||{},r=run(s),nm=mname(s);
 if(!s.camOk)return['No finder camera','Check its ribbon cable is pushed fully in and the latch is closed, then try again.','bad'];
 if(s.exp=='nofilter'&&!night(s))return['Check the solar film','The picture is far too bright. Point the scope away from the Sun, then check the film in the finder’s cap.','bad'];
 if(s.capturing)return['Setting the target','Hands off the scope while it measures.','warn',s.tcPct>=0?s.tcPct:5];
 if((starting||s.busy=='start')&&!r)return[pcm&&!linkOk(s)?'Connecting':'Starting',pcm&&!linkOk(s)?'Talking to your '+nm+'. This can take up to 20 seconds.':'',''  ,8];
 if(r){
  if(mcBusy(s)&&s.sun.covered!=2)return mcSay(s);
  if(mc.quiet&&(mc.st=='sub'||mc.st=='hold')&&s.sun.covered!=2)return['Checking your camera',mc.msg||'Centring the Sun in your main camera.','',85];
  if(s.mode=='centring'&&s.sun.covered==2)return['Something’s in the way','Branches or cloud are covering the Sun. The finder waits for it to clear, and the mount keeps tracking.','warn'];
  if(mc.warn&&holding(s))return['Holding the Sun',mc.msg,'warn'];
  if(holding(s)&&s.sun.covered)return['Holding the Sun','Something is partly covering it. The finder is steering by the edge it can still see.','warn'];
  if(mc.offer&&s.mode=='centring')return['Centre it in your camera?',mc.msg,'warn'];
  if(mc.st=='fail'&&!s.targetSet)return[s.visual?'Not in the eyepiece':'Not in your camera',mc.msg,'bad'];
  if(holding(s))return['Holding the Sun',s.holdS>=60?'For '+dur(s.holdS)+', never more than '+s.holdMax+'′ out.':mc.st=='done'&&!s.visual?'Centred in your main camera. Start imaging.':s.targetSet?(s.visual?'Centred. Enjoy the view.':'Centred. Start imaging.'):'Centred in the finder.','ok'];
  if(s.mode=='waiting'&&!pcm)return s.wait.seen?['Found it: stop the GoTo','The finder takes over once the Sun is still.','warn',Math.min(100,s.wait.stillS/3*100)]:['GoTo the Sun now','Use the ASIAIR, app or handset. The finder takes over once the Sun is in view.','warn'];
  if(s.mode=='waiting')return s.wait.seen?['Found the Sun','Letting the mount settle.','',45]:['Waiting for the Sun','It isn’t in view yet.','',35];
  if(s.mode=='finding')return s.pc.search>0?['Searching','Sweeping round where the Sun should be: '+s.pc.search+' of 48.','',30+s.pc.search/3]:['Finding the Sun','The mount is moving. Keep cables clear.','',30];
  if(s.mode=='calibrating')return['Learning your mount','Small moves to see how it responds. Hands off for a minute or two.','',55];
  return['Lining up','Bringing the Sun to the middle.','',70];}
 if(s.mode=='error')return['Something went wrong',s.hint||'The log says more, under Settings, Advanced.','bad'];
 if(s.pc.relocating)return['Looking for your ASIAIR','It isn’t at its usual address, so the finder is searching this WiFi'+(s.pc.relocPct>0?': '+s.pc.relocPct+'%':'')+'.','warn',Math.max(3,s.pc.relocPct||0)];
 if(s.autoWait)return['Waiting to start',s.autoNote||'It finds the Sun once the mount is connected and the Sun is up.',''];
 if(mountBad(s))return['Can’t reach your '+nm,s.pc.err+(/[.?!]$/.test(s.pc.err)?'':'.')+' Check it’s switched on and on the same WiFi.','bad'];
 if(s.filtersOff)return['Fit both solar filters','They came off for the Moon or a planet. Put both back on, then press Find.','warn'];
 // It stopped by itself: say why, until the next Find
 if(s.stopWhy&&s.targetSet&&s.stopWhy!=clearWhy&&!/ centred: /.test(s.stopWhy))return /^(Centred|Calibration saved)/.test(s.stopWhy)?['Done',s.stopWhy,'ok']:['Stopped',s.stopWhy.replace(/[.:]? Stopped\.?$/,'.')+' The mount may still be tracking, so keep the filters on.','bad'];
 if(!s.targetSet&&mc.st=='fail')return['Camera check stopped',mc.msg,'bad'];
 if(stopped&&s.targetSet)return['Stopped',(pcm?'The mount is still tracking. Send it home, and k':'K')+'eep the filters on until the scope points away from the Sun.',''];
 const see=s.sun.found&&!s.sun.partial?'The finder can see the Sun. ':'';
 if(!pcm)return['Ready',see+'Press Start, then GoTo the Sun.',''];
 return['Ready',see+(s.targetSet?'Press Find and it does the rest.':'Press Find. The first time, it also learns how your mount moves.'),''];}
function beep(){navigator.vibrate&&navigator.vibrate([200,100,200]);if(!actx||document.hidden)return;
 try{const o=actx.createOscillator(),g=actx.createGain();o.frequency.value=880;g.gain.value=.2;o.connect(g);g.connect(actx.destination);o.start();o.stop(actx.currentTime+.4);}catch(e){}}
document.addEventListener('click',()=>{if(!actx)try{actx=new(window.AudioContext||window.webkitAudioContext)();}catch(e){}},{once:true});
// Which screen: safety first, then what setup needs next, then the one the person opened
function screen(){const s=st,pcm=s.pc.drive>=1,mc=s.mc||{};
 if(s.safety===false&&!safeLocal)return'safety';
 if(s.useSet===false&&!useLocal||askAgain)return'use';
 if(nav&&nav!='home'&&V.includes(nav)&&!(nav=='night'&&(bodySel=='Sun'||run(s))))return nav;
 if(mc.hand)return'frame';
 if(wifiPick)return'pass';if(wifiChange)return'wifi';
 if(!s.targetSet&&!run(s)&&s.camOk&&pcm&&!starting&&!s.capturing&&!s.autoWait){
  if(!linkOk(s))return s.pc.ssid?'found':'wifi';
  if(!mountOk)return'found';}
 if(setupSeen&&!night(s)&&s.targetSet&&holding(s)&&!mcBusy(s)&&!mc.offer)return'done';
 return'home';}
const V=['filters','night','auto','frame','settings','mount','camera','sound','advanced','nudge','focus','log','case'];
const TICK=`<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM8 12.3l2.8 2.8L16.3 9.5" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>`,NOW=`<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 8v4l2.5 2" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>`,RING=`<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>`;
let shown='';
function render(){const s=st,pcm=s.pc.drive>=1,air=s.pc.drive==2,indi=s.pc.drive==3,r=run(s),mc=s.mc||{},hw=s.hw||{st4:true,screen:s.screen,button:true},lk=linkOk(s),vis=!!s.visual,hold=holding(s);
 if(s.safety===false&&safeLocal){if(Date.now()-safeAt>20000)safeLocal=0;  // the finder restarted since: ask again
  else if(Date.now()-safeSent>3000){safeSent=Date.now();cmd('safetyok');}}  // the finder missed it: send again
 if(!s.targetSet)setupSeen=1;if(r)stopped=0;
 const sc=screen();
 if(sc!=shown){shown=sc;document.querySelectorAll('section').forEach(e=>e.hidden=e.id!='v-'+sc);app.className=sc=='home'||sc=='frame'?'wide':'';
  const sl=$('v-'+sc).querySelector('.vslot');if(sl)sl.append($('vw'));scrollTo(0,0);if(sc=='pass')$('wpass').focus();}
 const [w,n,c,p]=summary();T('word',w);T('next',n);$('stat').className='status '+(c||'');hide('track',p==null);if(p!=null)$('bar').style.width=p+'%';
 const cue=hold?'hold':s.mode=='waiting'&&s.wait.seen&&!pcm?'seen':'';if(cue&&cue!=prevWord)beep();prevWord=cue;
 hide('runbar',!(r||s.autoWait)||sc=='home');T('runt',w);
 // Setup: which of the five steps, and what's done so far while it finds the Sun
 const inSet=!s.targetSet,stp=!r?3:mcBusy(s)||mc.offer||hold?5:4;hide('hsteps',!inSet);[...$('hsteps').querySelectorAll('i')].forEach((e,i)=>e.className=i<stp?'on':'');
 const cl=inSet&&r&&!hold&&!mcBusy(s);hide('clist',!cl);
 if(cl){const at=s.mode=='finding'||s.mode=='waiting'?0:s.mode=='calibrating'?1:2,h=['Turn the mount to the Sun','Learn how your mount moves','Centre it in the finder'].map((t,i)=>`<li class="${i<at?'y':i==at?'n':''}">${i<at?TICK:i==at?NOW:RING}${t}</li>`).join('');if($('clist').dataset.h!=at){$('clist').dataset.h=at;$('clist').innerHTML=h;}}
 // The picture: the finder's, or the main camera's large while it's being checked and small once it's centred
 const sub=air&&!vis&&!night(s)&&mc.subs>0&&(mcBusy(s)||mc.quiet||mc.offer||mc.st=='done'||mc.st=='fail')&&(r||mc.st=='fail'),big=sub&&sc=='home'&&(mcBusy(s)||!!mc.offer||(mc.quiet&&!hold)||mc.st=='fail');
 $('vw').className='view'+(big?' cam':'')+(s.exp=='nofilter'&&!night(s)?' flood':'');hide('subw',!(sub&&(big||(hold&&(sc=='home'||sc=='done')))));T('vtag',big?'Main camera':'Finder');
 if(sub&&mc.subs!==subSeen){subSeen=mc.subs;drawSub(mc);}
 // The buttons
 const mA=(t,k,a)=>{const m=$('main');T('main',t);m.className='btn '+k;m.dataset.act=a;m.hidden=false;m.disabled=!a;};
 if(s.capturing)mA('Cancel','stop','stop');else if(!s.camOk)mA('Try again','main','retrycam');
 else if(r||s.autoWait||starting)mA('Stop','stop','stop');  // waiting to start by itself: Stop skips it
 else if(s.exp=='nofilter'&&!night(s))mA('Check the film first','main','');else if(s.pc.relocating)mA('Searching…','main','');
 else if(mountBad(s))mA('Try again','main','pctest');else mA(night(s)?'Find '+tgt():pcm?'Find the Sun':'Start','main','start');
 const idle=!r&&!starting&&!s.capturing;
 if(r&&s.body)bodySel=s.body=='Sun'||s.body=='Moon'?s.body:(planet=s.body,'Planets');
 const nt=night(s),canN=!!s.nightTest&&pcm&&s.targetSet;if(!canN&&!r)bodySel='Sun';hide('bodyseg',!canN||!idle);hide('planetseg',!canN||!idle||bodySel!='Planets');T('ntgt',tgt());
 [...$('bodyseg').children].forEach(b=>b.setAttribute('aria-pressed',b.textContent==bodySel));[...$('planetseg').children].forEach(b=>b.setAttribute('aria-pressed',b.textContent==planet));
 hide('mcask',!(r&&mc.ask&&(!mc.auto||!!mc.err)));hide('mcdo',!(r&&mc.ask&&mc.auto&&!mc.err&&!mc.shoot));T('mcdo1',mc.step||mc.move?'Take a new':'Take a');
 hide('mcoffer',!(mc.offer&&r));hide('mcstop',!(r&&mcBusy(s)));hide('mcgo',!(mc.st=='fail'&&hold));T('mcstop',s.targetSet?'Skip this check':'Cancel this check');
 hide('frbtn',nt||!(hold&&s.targetSet&&!mcBusy(s)&&!mc.offer&&!(mc.quiet&&(mc.st=='sub'||mc.st=='hold'))));T('frbtn',mc.st=='frame'?'Finish moving the Sun':vis?'Point the scope a little off':'Move the Sun in the picture');
 // Live view: zoom in by itself while centring once the Sun is near the target, back out when it stops (a tap still changes it)
 const off=s.sun.found?Math.max(Math.abs(s.sun.x-s.target.x)/(s.w/8),Math.abs(s.sun.y-s.target.y)/(s.h/8)):9,az=s.mode=='centring'&&off<(autoZ?.9:.6);if(az!==autoZ){autoZ=az;zoom=az?4:1;}
 // Start by itself: only once set up, on the wireless routes
 const canAuto=pcm&&s.targetSet;hide('autorow',!canAuto);hide('dauto',!canAuto);hide('autohint',nt||!canAuto||!idle||!!c||s.autoWait);
 document.querySelectorAll('.autosw').forEach(e=>e.checked=!!s.autoStart);T('autosub',s.autoStart?'On: next time the mount connects':'Finds the Sun as soon as the mount connects');
 document.querySelectorAll('.autowhen').forEach(e=>e.textContent=air?'As soon as the ASIAIR app connects the mount':indi?'As soon as the INDI rig answers':'As soon as ASCOM Remote on the PC answers');
 T('dnp',vis?'The Sun is centred in your eyepiece and the finder is holding it.':'The Sun is centred in your main camera and the finder is holding it.');
 // Setup: WiFi and mount
 if(sc=='wifi'&&!wifiScanned)wifiScan();if(sc=='pass')T('pname',wifiPick);
 if(sc=='found'){const j=joined(s),jn=!j&&Date.now()-savedAt<30000;hide('mtok',!lk);hide('mlist',lk);
  T('mth',lk?'Found your '+mname(s):!j?(jn?'Joining '+s.pc.ssid:'Can’t join '+s.pc.ssid):scanning?'Looking for your mount':several?'Which mount is yours?':s.pc.err?'Can’t reach your '+mname(s):'Looking for your mount');
  T('mtp',lk?'It’s connected and your mount is answering.':!j?(jn?'This takes a few seconds.':'Check the password, and that the finder is in range.'):several&&!scanning?'The finder found more than one on '+s.pc.ssid+'.':s.pc.err&&!scanning?s.pc.err:'On '+s.pc.ssid+'. Make sure it’s switched on.');
  T('mtn',mname(s));T('mta',s.pc.link.replace('connected to ','').replace(/ \(device.*/,''));
  T('mtgo',lk?'Use this mount':j?'Look again':'Choose the WiFi again');$('mtgo').hidden=!lk&&(jn||scanning);$('mtgo').className='btn '+(several&&!lk?'quiet':'main');
  if(!lk&&j&&autoFind!==s.pc.ssid){autoFind=s.pc.ssid;mountScan();}}
 hide('fsteps',!inSet);
 // SolarFinder off: with the phone on SolarFinder and the finder on the second network with the mount linked, count
 // down 30 s and turn it off, so the phone goes back to its usual WiFi (Keep it on: until power-up)
 const ap=pcm&&!!s.pc.viaAp&&s.pc.apOn&&!s.pc.apStay&&lk&&!!s.pc.ip&&!apKept;hide('apnote',!ap);
 if(ap){if(!apCd0)apCd0=Date.now();const left=Math.max(0,30-Math.floor((Date.now()-apCd0)/1000));T('apcd',''+left);document.querySelectorAll('.apnet').forEach(e=>e.textContent=s.pc.ssid);T('apip',s.pc.ip);if(!left)apOffBtn();}else apCd0=0;
 // Moving the Sun in the picture (or centring it in the eyepiece by eye)
 const fr=mc.st=='frame',pic=!!mc.pic&&!vis;T('frh',mc.hand?'Centre it in the eyepiece':vis?'Point the scope':'Move the Sun');hide('frback',mc.hand);
 T('frmsg',mc.hand?(mc.msg||'Use the arrows until the Sun is in the middle.'):!r?'Press Find the Sun first: the mount follows each press.':fr?mc.msg:pic?'The arrows move the Sun in your camera’s picture.':'The arrows point the scope north, south, east and west.');
 ['Up','Left','Right','Down'].forEach((t,i)=>{const b=$('v-frame').querySelectorAll('.pad button')[i];b.disabled=!r||!s.targetSet&&!mc.hand;b.setAttribute('aria-label',pic?t:['North','East','West','South'][i]);const k=pic?'a':'l';if(b.dataset.k!=k){b.dataset.k=k;if(!b.dataset.a)b.dataset.a=b.innerHTML;b.innerHTML=pic?b.dataset.a:'<b>'+'NEWS'[i]+'</b>';}});
 T('frsave',mc.hand?'Done: it’s centred':'Keep it here');$('frsave').disabled=!fr&&!mc.hand;hide('frundo',!fr||mc.hand);
 // Settings
 $('night').checked=theme=='night';T('mountsum',(air?'ASIAIR':indi?'INDI':pcm?'PC':'ST-4')+(mountBad(s)?', not connected':''));T('camsum',mc.after==1?'Centres itself':'');T('camh',vis?'Eyepiece':'Main camera');
 $('camnav').querySelector('b').textContent=vis?'Eyepiece check':'Main camera';$('redo').disabled=!s.targetSet||s.capturing;
 hide('sndnav',!(s.voice&&s.voice.hw)&&!hw.screen);hide('voicerow',!(s.voice&&s.voice.hw));hide('scrrow',!hw.screen);T('scr',s.screen?'Screen found':'No screen found');
 const dk=hw.st4||s.pc.drive==0?'1':'0',ds=$('drivesel');if(ds.dataset.built!=dk){ds.dataset.built=dk;ds.innerHTML='<option value="2">ASIAIR</option><option value="1">PC (ASCOM)</option><option value="3">INDI</option>'+(dk=='1'?'<option value="0">ST-4 cable</option>':'');}
 hide('linkrow',!pcm);hide('st4set',pcm);hide('wifigrp',!pcm&&!s.pc.ssid);hide('handgrp',!pcm);hide('byhand',!pcm);
 T('link',s.pc.err?s.pc.err:lk?'Connected, '+s.pc.link.replace('connected to ','').replace(/ \(device.*/,''):'Connects when you press Find the Sun');
 T('wname',s.pc.ssid||'No WiFi chosen');T('sta',!s.pc.ssid?'':joined(s)?'Joined':s.pc.sta.startsWith('refused')?'It refused the password. Type it again.':'Not joined yet: out of range, or the name is wrong. It keeps trying.');T('paddr','http://sft.local'+(s.pc.ip?' or http://'+s.pc.ip:''));
 T('hostl',air?'ASIAIR address':indi?'Rig address':'PC address');T('hoste',indi?'For example stellarmate.local':'Blank: found by itself');document.querySelector('[data-k=ahost]').placeholder=indi?'needed':'automatic';
 hide('aportl',air||indi);hide('adevl',air||indi);hide('mtypel',air);T('mtypee',s.pc.altaz?'Alt-az: field rotation on':'');hide('relayrow',!air);
 document.querySelectorAll('[data-pc]').forEach(e=>{if(e!==document.activeElement)e.value=s.pc[e.dataset.pc];});
 hide('mcautorow',!(mc.after>=0));$('mcautosw').checked=mc.after==1;T('mcframed',mc.framed?'Paused: you saved your own framing. Check it now centres it again':'Takes a few Previews, only while the ASIAIR is idle');
 $('mcagain').disabled=nt||!hold||mcBusy(s);$('tgtbtn').disabled=s.body!='Sun'||s.capturing||!s.targetSet||!s.camOk;$('calbtn').disabled=r||s.capturing||!s.camOk;
 hide('keyrow',!air||vis);T('keyst',s.airKey?'Key loaded':'No key yet');hide('keyrm',!s.airKey);hide('exprow',!(air&&s.airKey&&s.sunExpUs));T('expv',s.sunExpUs?(s.sunExpUs>=1e5?(s.sunExpUs/1e6).toFixed(2)+' s':+(s.sunExpUs/1e3).toPrecision(3)+' ms'):'');
 if(s.frameSizes&&$('frsel').options.length!==s.frameSizes.length)$('frsel').innerHTML=s.frameSizes.map((n,i)=>'<option value="'+i+'">'+n.replace('x',' × ')+'</option>').join('');
 const ex={raonly:s.raOnly?1:0,frame:s.frameSize,decbl:s.decBl,use:s.visual?1:0,voice:s.voice&&s.voice.on?1:0,voicevol:s.voice?s.voice.vol:22,relay:s.relay||''};
 document.querySelectorAll('[data-k]:not([data-pc])').forEach(e=>{if(e===document.activeElement&&e.type!='checkbox'||e.dataset.busy)return;const k=e.dataset.k,v=k in s.cfg?s.cfg[k]:ex[k];if(e.type=='checkbox')e.checked=!!v;else if(v!==undefined)e.value=v;});
 const am=px=>(px*s.arcsecPerPx/60).toFixed(1)+'′ on the sky';T('dzeq',am(s.cfg.deadzone));T('cteq',am(s.cfg.caltarget));
 ['aec','gain'].forEach(k=>document.querySelector('[data-k='+k+']').disabled=!!s.cfg.autoexp);
 T('nmsg',!pcm?'Only with a WiFi mount.':r?'Stop the finder first.':'Moves the mount this far each press.');hide('nudgenav',!pcm);$('v-nudge').querySelectorAll('.pad button').forEach(b=>b.disabled=!pcm||r);
 hide('relay',pcm||!hw.st4);
 if(s.sharp>smax)smax=s.sharp;T('sharp',''+s.sharp);T('sharpmax',''+smax);$('sharpbar').style.width=(smax?100*s.sharp/smax:0)+'%';
 const lg=$('log'),end=lg.scrollTop+lg.clientHeight>=lg.scrollHeight-4;T('log',s.log.join('\n'));if(end)lg.scrollTop=lg.scrollHeight;T('fw',s.fw);
 hide('temprow',!s.temp);if(s.temp)T('tempv',Math.round(s.temp.c)+' °C (highest '+Math.round(s.temp.max)+' °C)');
 const hot=s.temp&&s.temp.c>=s.temp.hot;hide('hot',!hot);if(hot)T('hot','The finder is getting hot ('+Math.round(s.temp.c)+' °C): shade the case.');
 const su=s.sun;T('info',(su.found?`${s.body||'Sun'} at ${su.x.toFixed(1)}, ${su.y.toFixed(1)}, ${su.d.toFixed(1)} px across (expected ${s.expDiam.toFixed(1)}). Error ${s.errPx.toFixed(2)} px, ${s.errArcmin.toFixed(1)}′. `:(s.body||'Sun')+' not detected. ')
  +`Peak ${su.peak}, background ${su.bg}. ${s.sensor}, ${s.cfg.focal} mm lens, ${s.arcsecPerPx.toFixed(0)}″ per px. Exposure ${s.cfg.aec}, gain ${s.cfg.gain}. `
  +(s.cal.valid?`Calibration: RA ${s.cal.raSid.toFixed(2)}×, DEC ${s.cal.decSid.toFixed(2)}× sidereal. `:'Not calibrated. ')+`Free memory ${(s.heap/1024).toFixed(0)} KB (largest block ${(s.largest/1024).toFixed(0)} KB).`);
 draw();}
async function poll(){try{const r=await fetch('/status',{cache:'no-store'});st=await r.json();lastOk=Date.now();hide('lost',1);document.body.classList.remove('lost');}
 catch(e){if(Date.now()-lastOk>2500){T('lost',apGone?'SolarFinder WiFi is off. Put your phone on '+apGone[0]+', then open http://sft.local (or http://'+apGone[1]+').':'No answer from the finder. Check it’s switched on and your phone is on the same WiFi.');hide('lost',0);document.body.classList.add('lost');if(!st)hide('v-home',0);}return;}
 try{render();}catch(e){console.error(e);}}
// Once confirmed here it stays hidden, even if a status read already on its way still says not confirmed
let useLocal=0,askAgain=0,safeLocal=0,safeSent=0,safeAt=0,stopped=0;
function useSet(v){useLocal=1;askAgain=0;setField('use',v);}
function safeOk(){safeLocal=1;safeAt=safeSent=Date.now();st.safety=true;cmd('safetyok');}
// Every tap shows something at once, and says so if it never reached the finder. Connecting to the mount can take the
// finder 15 s. Stop is sent again until the finder has it; nothing else is (a Find sent
// twice could start the mount again after a Stop).
let tapN=0,starting=0;
function tapMsg(t,ms){const n=++tapN;T('tap',t);hide('tap',!t);if(t&&ms)setTimeout(()=>{if(n==tapN)hide('tap',1);},ms);}
// 503: the finder is in the middle of something with the mount. Ask again until it's free.
async function post(u,o){for(let i=0;;i++){const r=await fetch(u,o);if(r.status!=503||i>=40)return r;await wait(500);}}
async function send1(c,ms){const a=new AbortController(),t=setTimeout(()=>a.abort(),ms);
 try{const r=await post('/cmd?do='+c,{method:'POST',signal:a.signal});return r.ok;}catch(e){return false;}finally{clearTimeout(t);}}
let startAbort=0;
async function cmd(c){
 const link=c.startsWith('start')||c=='pctest';
 if(c=='stop'){starting=0;++startAbort;tapMsg('Stopping…');
  for(let i=0;i<20;i++){if(await send1('stop',4000)){tapMsg('');stopped=1;return poll();}tapMsg('Stopping: no answer from the finder yet, sending it again. If the mount is moving, stop it in its own app.');await wait(300);}
  tapMsg('The finder did not answer Stop. Stop the mount in its own app, or switch it off.');return;}
 const my=link?++startAbort:0;
 if(link){stopped=0;clearWhy='';if(c!='pctest')starting=1;else tapMsg('Testing the mount…');if(st)render();}
 const ok=await send1(c,link?45000:15000);
 // The finder answers at once and does it next: wait until it has.
 if(ok&&link){const t0=Date.now();do{await wait(400);await poll();}while(st.busy&&my==startAbort&&Date.now()-t0<90000);}
 if(link&&my!=startAbort)return;
 if(link)starting=0;
 if(!ok)tapMsg("That tap didn't reach the finder. Try again.",8000);else if(link)tapMsg('');
 return poll();}
function airKeySend(t){return post('/airkey',{method:'POST',headers:{'Content-Type':'text/plain'},body:t}).then(r=>r.text().then(m=>{if(!r.ok)alert(m);})).then(poll).catch(()=>alert('The finder didn\'t answer.'));}
function airKeyUp(f){const x=f.files&&f.files[0];f.value='';if(!x)return;if(x.size>4000){alert('That file is too big for a key (.pem).');return;}x.text().then(airKeySend);}
function autoSet(on){cmd('autostart&on='+on);}
function autoSw(e){if(e.checked){if(!st.autoStart){e.checked=false;go('auto');}}else if(st.autoStart)autoSet(0);}
const frStep=(v,b)=>{frS=v;seg(b);},nStep=(v,b)=>{nS=v;seg(b);};
function frame(d){cmd('frame&dir='+d+'&arcmin='+frS);}
function nudge(d){cmd('nudge&dir='+d+'&arcmin='+nS);}
// Find turns the scope to the Sun: both filters ticked first, once a day
const today=()=>new Date().toDateString();
function fchk(){$('fgo').disabled=!($('f1').checked&&$('f2').checked);}
function filtersOk(){try{localStorage.setItem('sfFilter',today())}catch(e){}go('');cmd('start&filters=1');}
function mainBtn(){const a=$('main').dataset.act;if(!st||!a)return;
 if(a=='start'&&night(st)){if(!nightReady||!st.filtersOff)return go('night');return findNight();}
 if(a=='start'){if(st.filtersOff)return go('filters');let k='';try{k=localStorage.getItem('sfFilter')}catch(e){}if(k!==today())return go('filters');}
 cmd(a);}
function setupBack(){if(wifiPick)wifiPick='';else if(wifiChange)wifiChange=0;else if(shown=='found'){wifiChange=1;wifiScanned=0;}else askAgain=1;render();}
function redo(){if(!confirm('Clear the saved target and do the first-time setup again?'))return;mountOk=0;setupSeen=1;go('');cmd('resettarget');}
function mtGo(){if(linkOk(st)){mountOk=1;render();}else if(joined(st))mountScan();else go('wifi');}
// ---- Pick a WiFi network, find the mount (Scan.ino) ----
let scanning=0,several=0;
async function scanRun(what,box,b,show){box.hidden=false;if(b)b.disabled=true;
 const msg=(t,bad)=>box.innerHTML='<p class="note" style="text-align:left;margin:12px 4px'+(bad?';color:var(--alert)':'')+'">'+t+'</p>';msg('Looking…');
 try{let r=await(await post('/scan?what='+what+'&start=1',{method:'POST'})).json();
  for(let i=0;i<60&&r.busy;i++){await wait(800);r=await(await post('/scan?what='+what,{cache:'no-store'})).json();if(r.busy&&r.pct!=null)msg('Looking on '+esc(r.net)+': '+r.pct+'%');}
  if(r.err)msg(esc(r.err),1);else show(box,r,msg);}
 catch(e){msg('No answer from the finder. Try again.',1);}if(b)b.disabled=false;}
function setField(k,v){return post('/set?'+k+'='+encodeURIComponent(v),{method:'POST'}).then(poll);}
const rowB=(d,t,v)=>`<button class="row" data-i="${d}"><div><b>${t}</b></div><span class="val">${v}</span><svg viewBox="0 0 24 24" class=chev aria-hidden="true"><path d="M9 5l7 7-7 7" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></button>`;
function wifiScan(){wifiScanned=1;return scanRun('wifi',$('wlist'),$('wagain'),(box,r,msg)=>{if(!r.items.length)return msg('No networks found. Search again, or set it by hand.',1);
 const sig=d=>d>=-55?'Strong':d>=-67?'Good':d>=-78?'Weak':'Very weak';
 box.innerHTML='<div class="rows">'+r.items.map((n,i)=>rowB(i,esc(n.ssid),sig(n.rssi)+(n.lock?'':', open'))).join('')+'</div>';
 box.querySelectorAll('button').forEach(x=>x.onclick=()=>{const n=r.items[x.dataset.i];wifiPick=n.ssid;$('wpass').value='';if(n.lock)render();else savePass();});});}
let apCd0=0,apKept=0,apGone=null;
function apOffBtn(){if(apGone)return;apGone=[st.pc.ssid,st.pc.ip];cmd('apoff');}
function apKeepBtn(){apKept=1;cmd('apkeep');}
function savePass(e,hand){if(e)e.preventDefault();const i=$(hand?'wpass2':'wpass'),pk=hand?'':wifiPick;i.blur();tapMsg('Saving…');
 post('/set?'+(pk?'wssid='+encodeURIComponent(pk)+'&':'')+'wpass='+encodeURIComponent(i.value),{method:'POST'}).then(r=>{if(!r.ok)throw 0;i.value='';wifiPick='';wifiChange=0;autoFind='';savedAt=Date.now();if(pk)st.pc.ssid=pk;tapMsg('');poll();}).catch(()=>tapMsg('That didn’t reach the finder. Try again.',8000));}
const KIND={1:'PC (ASCOM)',2:'ASIAIR',3:'INDI rig'};
function useMount(m){const host=m.kind==2&&m.gw?'':m.addr;let q='drive='+m.kind+'&ahost='+encodeURIComponent(host);if(m.kind==1)q+='&aport='+m.port;
 return post('/set?'+q,{method:'POST'}).then(poll).then(()=>cmd('pctest'));}
function mountScan(b){scanning=1;several=0;return scanRun('mounts',$(b?'mlist2':'mlist'),b,(box,r,msg)=>{if(!r.items.length)return msg('No mount found on '+esc(r.net)+'. Is the ASIAIR, rig or PC switched on and on this WiFi?',1);
 const port=m=>m.kind==1&&m.port!=11111?':'+m.port:'',lab=m=>KIND[m.kind]+' at '+esc(m.addr)+port(m);
 if(r.items.length==1){msg('Found '+lab(r.items[0])+'. Testing it…');return useMount(r.items[0]);}
 several=1;box.innerHTML=(b?'<p class="note" style="text-align:left;margin:12px 4px">More than one found. Which is yours?</p>':'')+'<div class="rows">'+r.items.map((m,i)=>rowB(i,KIND[m.kind],esc(m.addr)+port(m))).join('')+'</div>';
 box.querySelectorAll('button').forEach(x=>x.onclick=()=>{const m=r.items[x.dataset.i];several=0;msg(lab(m)+': testing it…');useMount(m);});}).finally(()=>{scanning=0;render();});}
function setTarget(){if(confirm('Replace the saved target with where the Sun is now? Only do this with the Sun centred in your main camera.')){cmd('settarget');go('');}}
function upd(){const f=$('fwfile').files[0];if(!f)return;if(!confirm('Stop the finder and install '+f.name+'?')){$('fwfile').value='';return;}const fd=new FormData();fd.append('fw',f,f.name);
 const x=new XMLHttpRequest();x.open('POST','/update');x.upload.onprogress=e=>{if(e.lengthComputable)T('updmsg','Uploading '+Math.round(100*e.loaded/e.total)+'%');};
 x.onload=()=>{T('updmsg',x.responseText);if(x.status==200)setTimeout(()=>location.reload(),12000);};x.onerror=()=>T('updmsg','Upload failed (connection lost).');x.send(fd);}
function btn(h){fetch('/cmd?do=btn&hold='+h,{method:'POST'}).then(()=>setTimeout(drawOled,150)).catch(()=>{});}
function drawOled(){if(shown!='case')return;fetch('/screen').then(r=>r.ok?r.arrayBuffer():null).then(b=>{if(!b||b.byteLength<1024)return;const d=new Uint8Array(b);
 const x=$('oled').getContext('2d'),im=x.createImageData(128,64);
 for(let p=0;p<8;p++)for(let i=0;i<128;i++){const v=d[p*128+i];for(let k=0;k<8;k++){const o=((p*8+k)*128+i)*4,on=(v>>k)&1;
  im.data[o]=on?150:0;im.data[o+1]=on?220:0;im.data[o+2]=on?255:0;im.data[o+3]=255;}}
 x.putImageData(im,0,0);}).catch(()=>{});}
function pulse(d){cmd('pulse&dir='+d+'&ms=3000');}
fetch('/cmd?do=time&t='+Date.now(),{method:'POST'}).catch(()=>{});
document.querySelectorAll('[data-k]').forEach(e=>e.addEventListener('change',()=>{const v=e.type=='checkbox'?(e.checked?1:0):e.value;e.dataset.busy=1;
 post('/set?'+e.dataset.k+'='+encodeURIComponent(v),{method:'POST'}).catch(()=>tapMsg('That didn’t reach the finder. Try again.',8000)).then(()=>{delete e.dataset.busy;poll();});}));
fromHash();poll();loadImg();setInterval(poll,500);setInterval(drawOled,300);
</script></body></html>)HTML";
