#pragma once
// Web UI: SFT, Solar Finder & Tracker. Snapshot based: the page polls /status (JSON) and reloads /snap.jpg,
// so no request ever blocks the finder loop. Overlay (target cross, detected disc, arrow) is drawn in the browser.
// Look: the astro tools' shared design (dgsgc.github.io/design/suite.css, version 1) with SFT's orange as the
// accent (icon, title, main buttons, focus). Dark, or the suite's light version ("Daylight") for use in sunshine:
// follows the phone until the header switch is used, then remembered on that phone.
// Layout: header and status bar stay at the top (state, what to do next, error); one main button; the first-time
// setup steps when no target is set; the live view (tap to zoom; zooms in by itself once centring is close); Mount
// (only Nudge during setup);
// Target and calibration, Settings and Tools folded away. Parts the hardware doesn't have (status "hw": ST-4
// relays, case screen, case button) are hidden.
// On a wide screen the controls and live view stay on the left and the cards sit on the right.
// Work on it on the Mac without the board: solar-finder/tools/page_preview.py.

static const char PAGE_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>SFT · Solar Finder &amp; Tracker</title>
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'%3E%3Cg fill='none' stroke='%23f2802e' stroke-width='2.6' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M3 10V5a2 2 0 0 1 2-2h5M22 3h5a2 2 0 0 1 2 2v5M29 22v5a2 2 0 0 1-2 2h-5M10 29H5a2 2 0 0 1-2-2v-5'/%3E%3Ccircle cx='16' cy='16' r='4.5'/%3E%3Cpath stroke-width='2' d='M16 7.5v1.5M16 23v1.5M7.5 16h1.5M23 16h1.5M10 10l1 1M21 21l1 1M22 10l-1 1M11 21l-1 1'/%3E%3C/g%3E%3C/svg%3E">
<script>var T='dark';try{T=localStorage.getItem('sfTheme')||(matchMedia('(prefers-color-scheme: light)').matches?'light':'dark')}catch(e){}document.documentElement.dataset.theme=T</script>
<style>
/* The suite's shared design (suite.css v1) with SFT's orange as the accent. Light = the suite's light version. */
:root{color-scheme:dark;
 --bg:#0f1216;--panel:#171b21;--panel-2:#1d2229;--field:#12161b;--line:#2a3038;--text:#e6e9ee;--text-2:#a9b2bf;--muted:#8a94a3;
 --accent:#f2802e;--on-accent:#1a0c02;--sel:rgba(242,128,46,.14);
 --ok:#4fb06d;--ok-bg:#132a1b;--warn:#f0a530;--warn-bg:#2e230e;--alert:#e5534b;--alert-bg:#4a1716;
 --font:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;--mono:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
 --r-card:12px;--r-ctl:8px}
:root[data-theme=light]{color-scheme:light;
 --bg:#f6f7f9;--panel:#fff;--panel-2:#eef1f4;--field:#fff;--line:#dde1e6;--text:#1b1f24;--text-2:#3f4752;--muted:#5d6673;
 --accent:#c4560e;--on-accent:#fff;--sel:rgba(196,86,14,.09);
 --ok:#1d7f39;--ok-bg:#e3f3e8;--warn:#8f5a00;--warn-bg:#fcefd4;--alert:#c62828;--alert-bg:#fde3e1}
*{box-sizing:border-box}
[hidden]{display:none!important}
html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--bg);color:var(--text);font:15px/1.4 var(--font)}
:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
.mut{color:var(--muted)}.small{font-size:13px}
.label{font-size:12.5px;font-weight:700;letter-spacing:.08em;text-transform:uppercase;color:var(--text-2);margin:0 0 10px}
h3{font-size:13.5px;font-weight:600;color:var(--text-2);margin:16px 0 6px}

/* Top: header (icon, name, Daylight/Dark) and the status bar, both stay put */
#top{position:sticky;top:0;z-index:5;background:var(--bg);padding:0 max(12px,env(safe-area-inset-right)) 8px max(12px,env(safe-area-inset-left))}
header,#stat,#lost,#hint,main{max-width:1180px;margin-left:auto;margin-right:auto}
header{display:flex;align-items:center;gap:10px;padding:max(10px,env(safe-area-inset-top)) 0 10px;border-bottom:1px solid var(--line);margin-bottom:10px}
.title{display:inline-flex;align-items:baseline;gap:8px;margin:0;font-size:17px;font-weight:600;color:var(--accent);white-space:nowrap;min-width:0}
.title svg{width:22px;height:22px;flex:none;align-self:center}
.title b{font-weight:700;letter-spacing:.04em}
.title .long{color:var(--text-2);font-weight:500;font-size:15px;overflow:hidden;text-overflow:ellipsis}
#theme{margin-left:auto;flex:none;min-height:34px;padding:0 12px;border-radius:999px;background:none;font-size:13px;font-weight:600;color:var(--text-2)}
#theme svg{width:16px;height:16px}
:root[data-theme=light] #theme .sun,:root:not([data-theme=light]) #theme .moon{display:none}
@media (max-width:420px){#theme .tl{display:none}#theme{width:34px;padding:0}}
@media (max-width:340px){.title .long{display:none}}
#stat{border-radius:var(--r-card);padding:10px 12px;background:var(--panel);border:1px solid var(--line);border-left:6px solid var(--line);display:flex;gap:10px;align-items:center}
#stat.ok{border-left-color:var(--ok);background:var(--ok-bg)}
#stat.warn{border-left-color:var(--warn);background:var(--warn-bg)}
#stat.bad{border-left-color:var(--alert);background:var(--alert-bg)}
#stat.flash{animation:fl .8s steps(1) infinite}@keyframes fl{50%{background:var(--panel)}}
#word{font-size:22px;font-weight:800;letter-spacing:.04em;line-height:1.15}
#stat.ok #word{color:var(--ok)}#stat.warn #word{color:var(--warn)}#stat.bad #word{color:var(--alert)}
#next{margin-top:2px;color:var(--text-2)}
#stnote{margin-top:4px;font-size:13px;color:var(--text-3,var(--text-2));opacity:.85}
#errbox{margin-left:auto;text-align:right;min-width:74px}
#err{font-size:28px;font-weight:800;line-height:1;font-variant-numeric:tabular-nums}#errlbl{font-size:12px;color:var(--muted);margin-top:2px}
#prog{height:6px;border-radius:3px;background:var(--line);margin-top:7px;overflow:hidden;display:none}#prog i{display:block;height:100%;background:var(--ok);width:0}
#lost{display:none;margin-top:8px;padding:8px 12px;border-radius:var(--r-ctl);background:var(--alert);color:#fff;font-weight:600}
#safety{position:fixed;inset:0;z-index:100;background:rgba(10,4,2,.96);overflow:auto;display:flex;align-items:flex-start;justify-content:center;padding:max(12px,env(safe-area-inset-top)) 12px max(12px,env(safe-area-inset-bottom))}
#safety .sfbox{margin:auto 0}
#safety .sfbox{max-width:520px;background:var(--panel);border:3px solid var(--alert);border-radius:14px;padding:20px 20px 14px;color:var(--text)}
#safety h2{margin:0 0 10px;color:var(--alert);font-size:24px;text-transform:uppercase;letter-spacing:.06em}
#safety .sfsun{font-size:44px;line-height:1;color:var(--alert)}#safety p,#safety li{font-size:15px;line-height:1.45}#safety ul{padding-left:20px;margin:8px 0 14px}
#safety button{width:100%;padding:14px;font-size:16px;margin-bottom:8px}
#usebox{position:fixed;inset:0;z-index:99;background:rgba(10,12,16,.96);overflow:auto;display:flex;align-items:flex-start;justify-content:center;padding:max(12px,env(safe-area-inset-top)) 12px max(12px,env(safe-area-inset-bottom))}
#usebox .sfbox{margin:auto 0;max-width:520px;background:var(--panel);border:2px solid var(--line);border-radius:14px;padding:20px 20px 12px;color:var(--text)}
#usebox h2{margin:0 0 8px;font-size:22px}#usebox p{margin:0 0 14px;color:var(--text-2)}
#usebox button{width:100%;padding:14px;font-size:18px;margin-bottom:10px;display:flex;flex-direction:column;align-items:center;gap:2px}
#usebox button span{font-size:13px;font-weight:400;opacity:.85}
.mcdo{display:none;margin:10px 0 4px;padding:10px 14px;border:2px solid var(--accent);border-radius:10px}
.mcdoh{font-weight:700;margin-bottom:4px}.mcdoh:empty{display:none}.mcdo ol{margin:0 0 6px;padding-left:22px;font-size:17px;line-height:1.6}.mcdo .saveic{width:1.15em;height:1.15em}
.saveic{width:1.05em;height:1.05em;vertical-align:-.15em;margin:0 .2em}
.mcbtns.yn>button{padding:14px;font-size:18px;white-space:nowrap}
#steps{display:flex;align-items:center;gap:4px;margin-top:8px;font-size:12px;font-weight:700;letter-spacing:.06em;text-transform:uppercase;color:var(--muted)}
#steps span+span::before{content:'›';margin-right:4px;color:var(--muted)}#steps span.done{color:var(--ok)}#steps span.done::after{content:' ✓'}#steps span.now{color:var(--text)}
#hint{margin-top:6px;color:var(--warn);font-weight:600;font-size:14px}
#hint:empty{display:none}
#hot{margin-top:6px;color:var(--warn);font-weight:600;font-size:14px}#hot:empty{display:none}

/* Layout. Phone: one column. 900 px+: main button and live view on the left (stays put), cards on the right. */
main{padding:4px max(12px,env(safe-area-inset-right)) max(24px,env(safe-area-inset-bottom)) max(12px,env(safe-area-inset-left))}
@media (min-width:900px){
 main{display:grid;grid-template-columns:minmax(0,1.15fr) minmax(0,1fr);gap:0 16px;align-items:start}
 .lcol{position:sticky;top:var(--toph,150px)}}

/* Buttons: the suite's main / normal / quiet, plus Stop */
button{font:inherit;font-weight:600;display:inline-flex;align-items:center;justify-content:center;gap:8px;min-height:42px;padding:8px 14px;
 border-radius:var(--r-ctl);border:1px solid var(--line);background:var(--panel-2);color:var(--text);cursor:pointer}
button:hover{border-color:var(--text-2)}
button:disabled{opacity:.45;cursor:default}button:disabled:hover{border-color:var(--line)}
button.main{background:var(--accent);border-color:var(--accent);color:var(--on-accent)}
button.main:hover{filter:brightness(1.08)}
button.stop{background:var(--alert);border-color:var(--alert);color:#fff}
button.quiet{background:none;border-color:transparent;color:var(--text-2);font-weight:500}
#main{width:100%;font-size:19px;min-height:56px;border-radius:var(--r-card)}
.row{display:flex;flex-wrap:wrap;gap:8px}.row>button{flex:1 1 0;min-width:0}
.sec{margin:8px 0 12px}.sec button{font-size:14px;padding:8px 6px}

/* Cards and folds */
.card{background:var(--panel);border:1px solid var(--line);border-radius:var(--r-card);padding:14px;margin:0 0 12px}
details>summary{list-style:none;cursor:pointer;display:flex;align-items:center;gap:8px}
details>summary::-webkit-details-marker{display:none}
details>summary::after{content:"";margin-left:auto;width:7px;height:7px;border-right:2px solid var(--muted);border-bottom:2px solid var(--muted);transform:rotate(-45deg);transition:transform .15s}
details[open]>summary::after{transform:rotate(45deg)}
details.card>summary{margin:-14px;padding:14px}
details.card>summary .label{margin:0}
details.card[open]>summary{margin-bottom:0}
details.more{margin-top:12px}
details.more>summary{font-size:13.5px;font-weight:600;color:var(--text-2);padding:10px 0 4px;border-top:1px solid var(--line)}

/* Live view */
.view{padding:8px}
#vw{position:relative}
canvas#cv{width:100%;aspect-ratio:4/3;background:#000;border-radius:var(--r-ctl);display:block;image-rendering:pixelated;touch-action:manipulation;cursor:zoom-in}
.tag{position:absolute;background:rgba(0,0,0,.62);color:#e6e9ee;font-size:12px;padding:3px 8px;border-radius:999px;pointer-events:none}
#zoomtag{right:8px;top:8px}#fpstag{left:8px;bottom:8px;color:#a9b2bf;font-size:11px}

/* Setup steps */
#setup{border-color:var(--accent);box-shadow:inset 0 0 0 1px var(--accent)}
#setup .label{color:var(--accent)}
.step{display:flex;gap:12px;padding:10px 0;border-top:1px solid var(--line)}.step:first-of-type{border-top:0}
.num{flex:0 0 26px;height:26px;border-radius:50%;border:1px solid var(--line);background:var(--panel-2);display:flex;align-items:center;justify-content:center;font-weight:700;font-size:13px;color:var(--text-2)}
.step.done .num{background:var(--ok);border-color:var(--ok);color:#fff}
.step.now .num{background:var(--accent);border-color:var(--accent);color:var(--on-accent)}
.step>div:last-child{flex:1;min-width:0}
@media (max-width:600px){.step .sbody{margin-left:-38px}
 #safety .sfbox{padding:14px 14px 8px;border-width:2px}#safety .sfsun{font-size:30px}#safety h2{font-size:19px;margin:2px 0 6px}
 #safety p,#safety li{font-size:14px;line-height:1.38}#safety p{margin:0 0 6px}#safety ul{margin:4px 0 10px;padding-left:18px}#safety li{margin-bottom:3px}#safety button{padding:12px;margin-bottom:4px}}  /* phones: a step's body uses the full width, under the number too */
.chk{font-size:14px;padding:1px 0}
.tgl{position:relative;display:inline-block;width:51px;height:31px;flex:none;cursor:pointer}.tgl input{opacity:0;width:0;height:0;position:absolute}
.tgl span{position:absolute;inset:0;border-radius:31px;background:var(--line);transition:background .2s}
.tgl span:before{content:'';position:absolute;left:2px;top:2px;width:27px;height:27px;border-radius:50%;background:#fff;box-shadow:0 1px 3px rgba(0,0,0,.35);transition:transform .2s}
.tgl input:checked+span{background:var(--ok)}.tgl input:checked+span:before{transform:translateX(20px)}
.swrow{display:flex;align-items:center;justify-content:space-between;gap:12px;margin:-2px 2px 12px}.swrow .swl{font-size:15px}.swrow .swl small{display:block;color:var(--muted);font-size:12.5px}

.shd{display:flex;align-items:center;justify-content:space-between;gap:8px}.shd b{font-size:15px}
.schip{font-size:11.5px;font-weight:700;padding:2px 9px;border-radius:10px;white-space:nowrap;background:var(--panel-2);color:var(--muted)}
.step.done .schip{background:var(--ok-bg);color:var(--ok)}.step.now .schip{background:var(--warn-bg);color:var(--warn)}
.step.next .shd b{color:var(--muted)}.ssay{font-size:14px;margin-top:3px}.ssay.ok{color:var(--ok)}.ssay.wait{color:var(--warn)}.ssay.bad{color:var(--alert)}
.chk.ok{color:var(--ok)}.chk.bad{color:var(--alert)}.chk.wait{color:var(--warn)}
.meter{height:8px;border-radius:4px;background:var(--line);overflow:hidden;margin:4px 0}.meter i{display:block;height:100%;background:var(--accent)}

/* Forms */
label{display:flex;justify-content:space-between;align-items:center;gap:10px;padding:8px 0;border-top:1px solid var(--line)}
label:first-of-type{border-top:0}label>span:first-child{flex:1}
input,select{font:inherit;font-size:15px;min-height:38px;padding:6px 8px;background:var(--field);color:var(--text);border:1px solid var(--line);border-radius:var(--r-ctl)}
input,select,textarea{font-size:16px}  /* 16px or more: an iPhone zooms the page into smaller text fields */
input[type=number]{width:92px}input[type=text],input[type=password]{width:170px;max-width:45vw}
input[type=checkbox]{width:22px;height:22px;min-height:0;accent-color:var(--accent)}
input[type=file]{border:0;padding:0;background:none;min-height:0}
.eq{font-size:12px;color:var(--muted);display:block}

/* Mount: nudge pad */
#pad{display:grid;grid-template-columns:repeat(3,64px);grid-template-rows:repeat(3,50px);gap:6px;justify-content:center;margin:8px 0}
#pad button{padding:0;font-size:17px}#pad .c{display:flex;align-items:center;justify-content:center}
#pad select{min-height:34px;padding:2px 4px}

/* Tools */
#oled{width:100%;max-width:384px;image-rendering:pixelated;border:6px solid #000;border-radius:6px;background:#000;display:block}
#log{font:12px/1.45 var(--mono);white-space:pre-wrap;max-height:260px;overflow-y:auto;background:var(--field);border:1px solid var(--line);padding:8px;border-radius:var(--r-ctl);color:var(--text-2)}
#info{line-height:1.5}
#mountsum{margin-left:auto;text-align:right}#mount>summary::after{margin-left:0}
.pickrow{padding:0 0 6px}.pickrow>button{min-height:30px;padding:2px 0;font-size:13.5px;color:var(--accent)}
.mcbox{display:none;gap:10px;align-items:center;margin-top:8px}.mcbox canvas{width:120px;height:90px;border-radius:6px;background:#000;flex:none;image-rendering:pixelated}
.mcbtns{display:flex;gap:8px;margin-top:8px}.mcbtns>button{flex:1}
.frame{padding:8px 0 10px;border-bottom:1px solid var(--line)}.frgrid{display:grid;grid-template-columns:repeat(3,64px);gap:6px;justify-content:center;margin:8px 0}.frgrid select{width:64px}
#s1net.joined .wifirow,#s1net.joined #passrow{display:none!important}#s1net:not(.joined) .wchg{display:none}.wchg{margin-top:2px;min-height:28px;padding:2px 10px;font-size:13px}
#s1net .findrow{padding-top:8px}#s1net .findrow>button.main{width:100%;min-height:44px;font-size:16px;color:var(--on-accent);padding:6px 12px}
.pick{display:flex;flex-direction:column;gap:6px;margin-top:4px}
.pick button{justify-content:space-between;width:100%;min-height:40px;font-weight:500;text-align:left}
.nethd{display:flex;align-items:center;justify-content:space-between;gap:8px;padding-top:6px}.nethd span{font-weight:600}.nethd button{min-height:28px;padding:2px 10px;font-size:13px;font-weight:600;color:var(--text);background:var(--panel-2);border-color:var(--line)}
.pick button.sel{border-color:var(--ok);color:var(--ok)}.pick button.sel span:first-child:before{content:'✓ '}
.pick #passrow{flex-direction:column;align-items:stretch;gap:6px;border:1px solid var(--ok);border-radius:var(--r-ctl);padding:8px 10px;background:var(--panel-2)}.pick #passrow .wpass{flex:1;width:auto!important}.pick #passrow .passl1{color:var(--ok);font-weight:600}.pick #passrow .passl1:before{content:'✓ '}
.pick .sg{font-size:12px;color:var(--muted);font-weight:500;white-space:nowrap}
label.stack{flex-direction:column;align-items:stretch;gap:6px}label.stack select{width:100%}
.step.next .num{color:var(--text)}
.netf label:first-of-type{border-top:1px solid var(--line)}
.fwpick{display:flex;gap:8px;align-items:center;margin-top:6px}.fwpick input{display:none}.fwpick .nm{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.tgtrow{display:flex;gap:10px;align-items:center;padding:8px 0;border-top:1px solid var(--line)}.tgtrow:first-of-type{border-top:0}.tgtrow>div{flex:1}.tgtrow button{flex:none;min-width:120px}
body.lost main{opacity:.45;pointer-events:none}
body.insetup .nsu{display:none!important}
@media (min-width:900px){body.insetup .lcol{position:static}}
</style></head><body>
<div id="top">
<div id="safety" style="display:none"><div class="sfbox">
<div class="sfsun" aria-hidden="true">☀</div><h2>Solar safety</h2>
<p><b>Never look at the Sun</b> with your eyes, or through any telescope, finder, binoculars or camera viewfinder, without a proper solar filter. <b>Even a moment can blind you permanently.</b></p>
<ul><li>Use only <b>certified solar filters</b> (ISO 12312-2 for viewing, or a full-aperture solar film or glass filter made for your scope). Never use the screw-in eyepiece "sun filters" sold with some scopes: they can crack.</li>
<li>Fit the filters on your main scope <b>and</b> on this finder <b>before</b> pointing at the Sun. Check them for scratches or pinholes every time.</li>
<li>Cap or filter any other finder on the scope.</li>
<li>The mount moves by itself. Keep clear, and never leave it pointing at the Sun with children or others nearby unsupervised.</li></ul>
<button class="main" onclick="safeOk()">I understand: my filters are on</button>
<div class="small mut">Shown each time the finder is switched on.</div></div></div>
<div id="usebox" style="display:none"><div class="sfbox">
<h2>How will you use the scope?</h2>
<p>The finder's steps follow what you choose. You can change it later under Settings.</p>
<button class="main" onclick="useSet(0)">Imaging<span>with a camera (ASIAIR, PC or other)</span></button>
<button class="main" onclick="useSet(1)">Visual<span>with an eyepiece</span></button></div></div>
<header><h1 class="title"><svg viewBox="0 0 32 32" aria-hidden="true"><g fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 10V5a2 2 0 0 1 2-2h5M22 3h5a2 2 0 0 1 2 2v5M29 22v5a2 2 0 0 1-2 2h-5M10 29H5a2 2 0 0 1-2-2v-5"/><circle cx="16" cy="16" r="4.5"/><path stroke-width="2" d="M16 7.5v1.5M16 23v1.5M7.5 16h1.5M23 16h1.5M10 10l1 1M21 21l1 1M22 10l-1 1M11 21l-1 1"/></g></svg><b>SFT</b><span class="long">Solar Finder &amp; Tracker</span></h1>
<button id="theme" onclick="setTheme(theme=='light'?'dark':'light')"><svg class="moon" viewBox="0 0 24 24" aria-hidden="true"><path d="M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5z" fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round"/></svg><svg class="sun" viewBox="0 0 24 24" aria-hidden="true"><g fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M2 12h2M20 12h2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/></g></svg><span class="tl">–</span></button></header>
<div id="stat"><div style="flex:1;min-width:0"><div id="word">…</div><div id="next">Connecting to the finder…</div><div id="stnote" hidden>Tells the finder where the Sun sits in its picture when the Sun is centred in your main camera. Saved, so you only redo it if the finder or the scope is moved.</div>
<div id="steps" hidden><span>Find</span><span>Centre</span><span>Hold</span></div>
<div id="prog"><i></i></div></div><div id="errbox"><div id="err">–</div><div id="errlbl">off target</div></div></div>
<div id="lost">No answer from the finder. Is the phone still on the SolarFinder WiFi?</div><div id="hint"></div><div id="hot"></div></div>
<main>
<div class="lcol">
<div class="card" id="apnote" style="display:none"><div class="small"><b>The finder is on <span class="apnet"></span>.</b> Put your phone back on <span class="apnet"></span>, then open <b>http://sft.local</b> (or <b>http://<span id="apip"></span></b>). Its own SolarFinder WiFi turns off in <b id="apcd">30</b> s.</div>
<div class="mcbtns" style="margin-top:8px"><button class="main" onclick="apOffBtn()">Turn it off now</button><button class="quiet" onclick="apKeepBtn()">Keep it on</button></div></div>
<button id="main" class="main" onclick="mainBtn()" style="margin-bottom:12px">…</button>
<div id="autohint" class="swrow" style="display:none"><div class="swl">Start by itself<small id="autosub">The mount finds the Sun when it connects</small></div><label class="tgl"><input type="checkbox" class="autosw" onchange="autoSw(this)"><span></span></label></div>
<div class="card" id="autoask" style="display:none"><h2 class="label">Start by itself</h2>
<div class="small">With this on, the finder starts <b>Find the Sun</b> by itself, and <b>the mount slews to the Sun with nobody pressing anything</b>:</div>
<ul class="small" style="margin:6px 0;padding-left:18px">
<li><span class="autowhen">As soon as the finder can reach the mount</span>, and only when the Sun is at least 5° up.</li>
<li>Once each time the mount connects. Stop works as usual, and Stop while it waits skips it until the finder is next switched on.</li>
<li>Before you power up: <b>solar filters on both scopes</b>, nothing in the mount's way, cables free.</li></ul>
<div class="mcbtns"><button class="main" onclick="autoSet(1)">I understand: turn it on</button><button class="quiet" onclick="autoAsk(0)">Cancel</button></div></div>
<div class="card" id="setup" style="display:none">
<div class="step" id="s1"><div class="num">1</div><div><div class="shd"><b id="s1h">Connect the mount</b><span class="schip"></span></div><div class="ssay" id="s1say"></div><div class="sbody">
<div class="small mut" id="s1t" style="margin-top:6px"></div>
<div id="s1net" class="netf">
<div class="pickrow wifirow"><div class="nethd"><span>Available WiFi networks</span><button class="quiet" onclick="wifiScan(this)">Search again</button></div><div class="pick" hidden></div></div>
<div id="passhome"></div><label id="passrow"><span class="passl1">WiFi password</span><span style="display:flex;gap:6px"><input type="password" class="wpass" maxlength="64" placeholder="unchanged" style="width:120px"><button class="wsave" onclick="savePass(this)">Save</button></span></label>
<button class="wchg" onclick="wifiChange=1;render()">Change WiFi</button>
<div class="pickrow findrow"><button class="findbtn main" onclick="mountScan(this)">Find my mount</button><div class="pick" hidden></div></div></div>
<details class="more" id="s1hand"><summary>Set the mount type and address by hand</summary>
<label class="s1host"><span><span>WiFi name</span><span class="eq">Only for a hidden network</span></span><input type="text" data-k="wssid" data-pc="ssid" maxlength="32" placeholder="none"></label>
<select data-k="drive" data-pc="drive" class="drivesel" style="margin-top:6px;width:100%"></select>
<label class="s1host"><span><span class="hostl">Address</span><span class="eq hoste"></span></span><input type="text" data-k="ahost" data-pc="host" maxlength="39" placeholder="automatic"></label>
<div class="s1host" style="text-align:right;margin-top:6px"><button onclick="cmd('pctest')">Test the mount link</button></div></details></div></div></div>
<div class="step" id="s2"><div class="num">2</div><div><div class="shd"><b>Find the Sun</b><span class="schip"></span></div><div class="ssay" id="s2say"></div><div class="sbody">
<div class="small mut" id="s2t" style="margin-top:4px"></div></div></div></div>
<div class="step" id="s4"><div class="num">3</div><div><div class="shd"><b id="s4h">Check with your main camera</b><span class="schip"></span></div><div class="ssay" id="s4say"></div><div class="sbody">
<div class="small mut" id="s4t"></div>
<div id="mcdo" class="mcdo"><div id="mcdoh" class="mcdoh"></div><ol><li><span id="mcdo1">Take a</span> <b>Preview</b> in the ASIAIR app</li><li>Press <svg class="saveic" viewBox="0 0 24 24" aria-hidden="true"><path d="M8.5 4H6.5a2.5 2.5 0 0 0-2.5 2.5v11a2.5 2.5 0 0 0 2.5 2.5h11a2.5 2.5 0 0 0 2.5-2.5v-11A2.5 2.5 0 0 0 17.5 4h-2M12 2.5v11.5M8 10.5l4 4 4-4" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg><b>Save</b></li></ol><div class="small mut">The finder checks it automatically.</div></div>
<div id="mcbox" class="mcbox"><canvas id="mcsub" width="160" height="120"></canvas><div class="small mut" id="mcmsg"></div></div>
<div id="mcask" class="mcbtns yn"><button class="main" onclick="cmd('mcyes')">Yes</button><button onclick="cmd('mcno')">No</button></div>
<div id="mcoffer" class="mcbtns"><button class="main" onclick="cmd('mccentre')">Centre it</button><button class="quiet" onclick="cmd('mcnothanks')">No thanks</button></div>
<div id="mchand" style="display:none"><div class="frgrid"><span></span><button data-d="0" onclick="frame(this)">↑</button><span></span>
<button data-d="2" onclick="frame(this)">←</button><select class="frstep"><option value="1">1′</option><option value="3" selected>3′</option><option value="10">10′</option></select><button data-d="3" onclick="frame(this)">→</button>
<span></span><button data-d="1" onclick="frame(this)">↓</button><span></span></div>
<div class="mcbtns"><button class="main" onclick="cmd('framesave')">Done: it's centred</button></div></div>
<div class="mcbtns"><button id="mcgo" onclick="cmd('mcstart')">Check now</button><button class="quiet" id="mcstop" onclick="cmd('mccancel')">Cancel</button></div></div></div></div></div>
<div class="card view"><div id="vw"><canvas id="cv" width="640" height="480" onclick="zoom=zoom==1?4:1;draw()"></canvas>
<span id="zoomtag" class="tag">Tap to zoom</span><span id="fpstag" class="tag">–</span></div></div>
</div>
<div class="rcol">
<details class="card" id="mount"><summary><h2 class="label">Mount</h2><span id="mountsum" class="small mut"></span></summary><div style="margin-top:6px">
<label class="stack nsu"><span>Moves the mount with</span><select data-k="drive" data-pc="drive" class="drivesel"></select></label>
<div id="pcset">
<div class="small mut nsu" style="margin:4px 0 6px"><span id="pcintro">The PC runs ASCOM Remote with the mount's driver.</span></div>
<label class="nsu"><span>Mount: <b id="link">–</b></span><button onclick="cmd('pctest')">Test</button></label>
<div id="pcerr" class="small nsu" style="color:var(--alert)"></div>
<h3>Nudge <span class="small mut">(finder stopped)</span></h3>
<div id="pad"><span></span><button onclick="nudge(0)">N</button><span></span>
<button onclick="nudge(2)">E</button><div class="c"><select id="nstep" aria-label="Nudge step"><option value="1">1′</option><option value="5" selected>5′</option><option value="20">20′</option><option value="60">60′</option></select></div><button onclick="nudge(3)">W</button>
<span></span><button onclick="nudge(1)">S</button><span></span></div>
<details class="more nsu"><summary id="netsum">Network and PC address</summary>
<label><span><span class="ssidl">WiFi name</span><span class="eq sside"></span></span><input type="text" data-k="wssid" data-pc="ssid" maxlength="32" placeholder="none"></label>
<div class="pickrow"><button class="quiet" onclick="wifiScan(this)">Choose from the networks it can see</button><div class="pick" hidden></div></div>
<label><span class="passl">WiFi password</span><span style="display:flex;gap:6px"><input type="password" class="wpass" maxlength="64" placeholder="unchanged" style="width:120px"><button onclick="savePass(this)">Save</button></span></label>
<label><span><span class="hostl">PC address</span><span class="eq hoste">Blank: find it automatically</span></span><input type="text" data-k="ahost" data-pc="host" maxlength="39" placeholder="automatic"></label>
<div class="pickrow findrow"><button class="quiet findbtn" onclick="mountScan(this)">Find my mount on this WiFi</button><div class="pick" hidden></div></div>
<label id="aportl"><span>Alpaca port</span><input type="number" data-k="aport" data-pc="port" min="1" max="65535"></label>
<label id="adevl"><span>Mount device number<span class="eq">−1: the first one</span></span><input type="number" data-k="adev" data-pc="dev" min="-1" max="99"></label>
<div class="small mut">WiFi: <span id="sta">–</span></div></details></div>
<div id="st4set" class="small mut">Plug the finder's ST-4 lead into the mount's guide port. Start the finder, then GoTo the Sun with the ASIAIR or handset: it tells you when to stop the GoTo and takes over.</div></div></details>

<details class="card" id="tgtd"><summary><h2 class="label">Target and calibration</h2></summary><div style="margin-top:6px">
<div class="tgtrow"><div class="small mut">Measures how the mount moves the Sun. Done by itself the first time; redo it after changing the mount or its guide speed.</div><button id="calbtn" onclick="cmd('calibrate')">Calibrate</button></div>
<div class="frame"><b>Frame your shot</b> <span class="small mut" id="frhint"></span>
<div class="frgrid"><span></span><button data-d="0" onclick="frame(this)">↑</button><span></span>
<button data-d="2" onclick="frame(this)">←</button><select class="frstep"><option value="1">1′</option><option value="3" selected>3′</option><option value="10">10′</option></select><button data-d="3" onclick="frame(this)">→</button>
<span></span><button data-d="1" onclick="frame(this)">↓</button><span></span></div>
<div class="mcbtns"><button class="main" id="frsave" onclick="cmd('framesave')">Save framing</button><button class="quiet" id="frundo" onclick="cmd('mccancel')">Undo</button></div>
<div class="small mut" id="frmsg"></div></div>
<div class="tgtrow"><div class="small mut">Checks the Sun is in your main camera's picture (and centres it when it can), then saves the target.</div><button id="mcagain" onclick="cmd('mcstart')">Check main camera</button></div>
<div class="tgtrow" id="autorow"><div class="small mut"><b>Start by itself:</b> <span id="autost">off</span><span id="autonote"></span></div><label class="tgl"><input type="checkbox" class="autosw" onchange="autoSw(this)"><span></span></label></div>
<div class="tgtrow"><div class="small mut">Moves the target to where the Sun is now. Only with the Sun centred in your main camera.</div><button id="tgtbtn" onclick="setTarget()">Set target here</button></div>
<details class="more" id="focusd"><summary>Focus check <span class="small mut">(focused before shipping)</span></summary>
<div class="small mut">Only if the finder's lens has been turned or knocked: turn it slowly for the highest number.</div>
<div style="display:flex;align-items:center;gap:8px"><b id="sharp" style="font-size:22px;font-variant-numeric:tabular-nums">–</b><div class="meter" style="flex:1"><i id="sharpbar"></i></div>
<span class="small mut">best <span id="sharpmax">0</span></span><button class="quiet small" style="min-height:30px;padding:2px 8px" onclick="smax=0">Reset</button></div></details>
<div class="tgtrow"><div class="small mut">Clears the target and shows the first-time setup again.</div><button id="redo" onclick="if(confirm('Clear the saved target and do the first-time setup again?'))cmd('resettarget')">Redo setup</button></div></div></details>
<details class="card" id="setd"><summary><h2 class="label">Settings</h2></summary><div id="cfg" style="margin-top:6px">
<label><span>Using the scope for</span><select id="usesel" data-k="use"><option value="0">Imaging (a camera)</option><option value="1">Visual (an eyepiece)</option></select></label>
<label id="relayrow" style="display:none"><span><span>Astro Rig Monitor relay</span><span class="eq">Found by itself if the monitor relays this ASIAIR. off: always direct</span></span><input type="text" data-k="relay" maxlength="40" placeholder="automatic"></label>
<div id="keyrow" style="display:none"><label><span><span>ASIAIR key <b id="keyst" class="small"></b></span><span class="eq">Your own key from the ASIAIR app (as for the Plan Sender): the finder then takes and saves the main camera's Previews itself</span></span><span><input type="file" id="keyf" accept=".pem,.key,.txt" style="display:none" onchange="airKeyUp(this)"><button type="button" onclick="$('keyf').click()">Upload</button> <button type="button" id="keyrm" class="quiet" onclick="if(confirm('Remove the ASIAIR key? You then take the Previews in the ASIAIR app.'))airKeySend('')">Remove</button></span></label></div>
<div id="exprow" style="display:none"><label><span><span>Sun exposure <b id="expv" class="small"></b></span><span class="eq">Learned from your last saved Preview that showed the Sun. Used when the ASIAIR app is set over 1 s (yours is put back after)</span></span><button type="button" class="quiet" onclick="cmd('forgetexp')">Forget</button></label></div>
<div id="voicerow" style="display:none"><label><span>Voice<span class="eq">A DFPlayer speaker says what the finder is doing</span></span><input type="checkbox" data-k="voice"></label>
<label><span>Voice volume</span><input type="range" min="0" max="30" data-k="voicevol"></label>
<label><span>Test the voice</span><button type="button" onclick="cmd('say&amp;n=18')">Say something</button></label></div>
<label><span>Lens focal length (mm)</span><input type="number" data-k="focal" step="0.5" min="2"></label>
<label><span>Keep guiding once centred<span class="eq">Off: stop once the Sun is on target</span></span><input type="checkbox" data-k="hold"></label>
<label><span>RA only<span class="eq">For mounts with no Dec drive: set Dec by hand</span></span><input type="checkbox" data-k="raonly"></label>
<label class="scrrow"><span>Screen on the case<span class="eq" id="scr">–</span></span><select data-k="disp"><option value="0">SH1106 (1.3″)</option><option value="1">SSD1306 (0.96″)</option></select></label>
<label class="scrrow"><span>Screen upside down</span><input type="checkbox" data-k="dflip"></label>
<details class="more"><summary>Advanced: guiding and exposure</summary>
<label><span>Close enough (px)<span class="eq" id="dzeq"></span></span><input type="number" data-k="deadzone" step="0.1" min="0.1"></label>
<label><span>Correction strength<span class="eq">0.1 gentle to 1 full</span></span><input type="number" data-k="aggr" step="0.05" min="0.1" max="1"></label>
<label><span>Wait after each move (ms)</span><input type="number" data-k="settle" step="100" min="0"></label>
<label><span>DEC backlash (ms)<span class="eq">Measured by calibration; added when DEC reverses. 0: off</span></span><input type="number" data-k="decbl" step="250" min="0" max="30000"></label>
<label><span>Calibration distance (px)<span class="eq" id="cteq"></span></span><input type="number" data-k="caltarget" step="0.5" min="2"></label>
<label><span>Auto exposure</span><input type="checkbox" data-k="autoexp"></label>
<label><span>Exposure<span class="eq">1 to 1200, when auto is off</span></span><input type="number" data-k="aec" min="1" max="1200"></label>
<label><span>Gain<span class="eq">0 to 30</span></span><input type="number" data-k="gain" min="0" max="30"></label>
<label><span>Frame size<span class="eq">Bigger: finer guiding, slower live view. Restarts the camera</span></span><select data-k="frame" id="frsel"></select></label></details></div></details>

<details class="card" id="tools"><summary><h2 class="label">Tools</h2></summary><div style="margin-top:4px">
<div id="casescr"><h3 style="margin-top:8px">Case screen</h3><div class="small mut" style="margin-bottom:6px">What the screen on the case shows. The buttons work like the case button.</div>
<canvas id="oled" width="128" height="64"></canvas>
<div class="row" style="margin-top:8px"><button onclick="btn(0)">Press</button><button onclick="btn(1)">Hold</button></div></div>
<div id="relay"><h3>Relay test <span class="small mut">(finder stopped; each closes for 3 s)</span></h3>
<div class="row"><button onclick="pulse(0)">RA+</button><button onclick="pulse(1)">RA−</button><button onclick="pulse(2)">DEC+</button><button onclick="pulse(3)">DEC−</button></div></div>
<h3>Log</h3><div id="log">–</div>
<h3>Details</h3><div id="info" class="small mut"></div>
<button id="retry" onclick="cmd('retrycam')" style="display:none;margin-top:8px">Retry camera</button>
<h3>Firmware</h3><div class="small mut">Installed: <span id="fw">–</span></div>
<div class="small mut" id="temprow" style="display:none">Temperature (the finder's chip): <span id="tempv"></span></div>
<div class="fwpick"><input type="file" id="fwfile" accept=".bin" onchange="$('fwname').textContent=this.files[0]?this.files[0].name:'No file chosen'">
<button onclick="$('fwfile').click()">Choose .bin file</button><span id="fwname" class="small mut nm">No file chosen</span>
<button class="main" onclick="upd()">Install</button></div><div id="updmsg" class="small" style="color:var(--warn)"></div></div></details>
</div>
</main>
<script>
let subSeen=-1,st=null,busy=false,smax=0,zoom=1,lastOk=0,prevWord='',autoZ=false,mOpen=null,s1Opened=0,theme=document.documentElement.dataset.theme||'dark',actx=null;
let img=null,ld=null;  // img: the last whole picture (stays on screen); ld: the one being fetched
const $=id=>document.getElementById(id);
function setTheme(t,keep){theme=t;document.documentElement.dataset.theme=t;const b=$('theme'),nx=t=='light'?'Dark':'Daylight';
 b.querySelector('.tl').textContent=nx;b.title='Switch to '+nx.toLowerCase()+' colours';b.setAttribute('aria-label',b.title);
 if(!keep)try{localStorage.setItem('sfTheme',t);}catch(e){}}
setTheme(theme,true);
// The status bar's height, so the left column sticks just below it on a wide screen
const topEl=$('top');function topH(){document.documentElement.style.setProperty('--toph',(topEl.offsetHeight+8)+'px');}
window.addEventListener('resize',topH);
// ---- Live view: frame in finder pixels -> canvas, with zoom around the target ----
function draw(){const c=$('cv'),x=c.getContext('2d'),W=c.width,H=c.height;x.imageSmoothingEnabled=false;
 const fw=st?st.w:320,fh=st?st.h:240,vw=fw/zoom,vh=fh/zoom;
 let vx=0,vy=0;if(st&&zoom>1){vx=Math.min(Math.max(st.target.x-vw/2,0),fw-vw);vy=Math.min(Math.max(st.target.y-vh/2,0),fh-vh);}
 const k=W/vw,P=(px,py)=>[(px+.5-vx)*k,(py+.5-vy)*k];
 x.fillStyle='#000';x.fillRect(0,0,W,H);
 if(img)x.drawImage(img,vx*img.naturalWidth/fw,vy*img.naturalHeight/fh,vw*img.naturalWidth/fw,vh*img.naturalHeight/fh,0,0,W,H);
 $('zoomtag').textContent=zoom>1?zoom+'× (tap for whole view)':'Tap to zoom';c.style.cursor=zoom>1?'zoom-out':'zoom-in';if(!st)return;
 const [tx,ty]=P(st.target.x,st.target.y),r=Math.max(6,st.expDiam/2)*k;
 x.lineWidth=2;x.strokeStyle=st.targetSet?'#4fb06d':'#8a94a3';x.beginPath();
 x.moveTo(tx-r-14,ty);x.lineTo(tx-r+3,ty);x.moveTo(tx+r-3,ty);x.lineTo(tx+r+14,ty);
 x.moveTo(tx,ty-r-14);x.lineTo(tx,ty-r+3);x.moveTo(tx,ty+r-3);x.lineTo(tx,ty+r+14);x.stroke();
 x.beginPath();x.arc(tx,ty,Math.max(2,st.deadzone*k),0,7);x.stroke();
 if(!st.sun.found)return;const [sx,sy]=P(st.sun.x,st.sun.y);
 x.strokeStyle='#f2802e';x.lineWidth=2;x.beginPath();x.arc(sx,sy,(st.sun.d/2+1.5)*k,0,7);x.stroke();
 const dx=tx-sx,dy=ty-sy,L=Math.hypot(dx,dy);
 if(st.targetSet&&st.errPx>st.deadzone&&L>r+8){const ux=dx/L,uy=dy/L,a0=(st.sun.d/2+3)*k,ex=tx-ux*6,ey=ty-uy*6;
  x.strokeStyle='#4b95e3';x.fillStyle='#4b95e3';x.lineWidth=3;x.beginPath();x.moveTo(sx+ux*a0,sy+uy*a0);x.lineTo(ex,ey);x.stroke();
  x.beginPath();x.moveTo(ex+ux*4,ey+uy*4);x.lineTo(ex-ux*14-uy*8,ey-uy*14+ux*8);x.lineTo(ex-ux*14+uy*8,ey-uy*14-ux*8);x.fill();}}
let nImg=0,tImg=Date.now(),imgT=0;
// A picture that never arrives (WiFi dropped mid-way) would stop the live view for good: give up after 6 s
setInterval(()=>{if(busy&&Date.now()-imgT>6000){ld=null;busy=false;loadImg();}},2000);
function loadImg(){if(busy)return;busy=true;imgT=Date.now();
 const n=new Image();ld=n;
 n.onload=()=>{if(ld!==n)return;img=n;busy=false;draw();nImg++;const t=Date.now();if(t-tImg>=2000){$('fpstag').textContent=(1000*nImg/(t-tImg)).toFixed(1)+' pictures/s';nImg=0;tImg=t;}setTimeout(loadImg,60);};
 n.onerror=()=>{if(ld!==n)return;busy=false;setTimeout(loadImg,1000);};n.src='/snap.jpg?t='+Date.now();}
// ---- What the finder is doing, in one word, one line and a colour ----
const linkOk=s=>s.pc.link.startsWith('connected');
// Mount route needs attention: a connection attempt failed (the finder connects on Find or Test)
const mountBad=s=>s.pc.drive>=1&&!linkOk(s)&&!!s.pc.err&&(s.mode=='idle'||s.mode=='error');
const holding=s=>s.mode=='centring'&&s.stateText.startsWith('HOLDING');
function summary(){const s=st,pcm=s.pc.drive>=1,air=s.pc.drive==2,run=s.mode!='idle'&&s.mode!='error';
 if(!s.camOk)return['NO CAMERA','Camera not found. Check its ribbon cable is pushed fully in and the latch is closed, then press Retry camera.','bad'];
 if(s.exp=='nofilter')return['CHECK THE FILTER','Overexposed even at the shortest exposure: the solar filter may be missing or damaged.','bad flash'];
 if(s.capturing)return['SETTING TARGET','Hands off the rig while it measures.','warn'];
 // Wireless routes: one button and done, so three plain stages (the details are in the log under Tools)
 if(pcm&&s.mode!='idle'&&s.mode!='error'){
  const mc=s.mc||{};
  if(mc.hand)return['CENTRE IT IN THE EYEPIECE','Use the arrows, then press Done.','warn flash'];
  if(mc.st=='sub')return mc.ask?(s.visual?['LOOK IN THE EYEPIECE','Is the Sun in view? Answer below.','warn flash']:mc.auto&&!mc.err?[mc.step?'SEARCHING · STEP '+mc.step:mc.move?'CENTRING · MOVE '+mc.move:mc.shoot?'TAKING A PREVIEW':'SAVE A PREVIEW',mc.shoot?mc.msg:mc.step||mc.move?'The finder moved the scope. Take a Preview and save it.':'The finder holds the Sun and checks each Preview you save.',mc.shoot?'warn':'warn flash']:['LOOK AT YOUR MAIN CAMERA','Is the Sun in its picture? Answer below.','warn flash']):mc.cont?['CHECKING YOUR MAIN CAMERA',mc.msg,'warn']:mc.shoot?['TAKING A PREVIEW',mc.msg,'warn']:['TAKE A PREVIEW AND SAVE IT',mc.msg,'warn flash'];
  if(mc.st=='hold')return[s.visual?'MOVING THE SCOPE':'CHECKING YOUR MAIN CAMERA',mc.msg,'warn'];
  if(mc.offer&&s.mode=='centring')return['CENTRE IT IN YOUR MAIN CAMERA?',mc.msg,'warn'];
  if(mc.st=='fail'&&!s.targetSet)return[s.visual?'SUN NOT IN THE EYEPIECE':'SUN NOT IN YOUR MAIN CAMERA',mc.msg,'bad'];
  if(holding(s))return['HOLDING',s.holdS>=60?'Holding for '+dur(s.holdS)+', within '+s.holdMax+'′ all the time.':'Centred. Start your capture.','ok'];
  if(s.mode=='finding'||s.mode=='waiting')return['FINDING THE SUN','The mount is moving. Nothing to do.','warn'];
  return['CENTRING',s.mode=='calibrating'?'Learning how the mount moves. The first time takes a minute or two.':'Lining up.','warn'];}
 if(run&&s.mc&&s.mc.hand)return['CENTRE IT IN THE EYEPIECE','Use the arrows, then press Done.','warn flash'];
 if(run&&s.mc&&(s.mc.st=='sub'||s.mc.st=='hold'))return s.mc.ask?(s.visual?['LOOK IN THE EYEPIECE','Is the Sun in view? Answer below.','warn flash']:s.mc.auto&&!s.mc.err?[s.mc.step?'SEARCHING · STEP '+s.mc.step:s.mc.move?'CENTRING · MOVE '+s.mc.move:s.mc.shoot?'TAKING A PREVIEW':'SAVE A PREVIEW',s.mc.shoot?s.mc.msg:s.mc.step||s.mc.move?'The finder moved the scope. Take a Preview and save it.':'The finder holds the Sun and checks each Preview you save.',s.mc.shoot?'warn':'warn flash']:['LOOK AT YOUR MAIN CAMERA','Is the Sun in its picture? Answer below.','warn flash']):[s.visual?'MOVING THE SCOPE':'CHECKING YOUR MAIN CAMERA',s.mc.msg,'warn'];
 switch(s.mode){
 case'error':return['ERROR',s.hint||'See the log under Tools.','bad'];
 case'waiting':return s.wait.seen?['SUN FOUND',pcm?'Letting the mount settle before taking over.':'Stop the GoTo now. Taking over once the Sun is still.','warn flash']
  :['WAITING',pcm?'Waiting for the Sun to come back into view.':'GoTo the Sun now (ASIAIR, app or handset). I take over once it is in view.','warn'];
 case'finding':return s.pc.search>0?['SEARCHING','Sweeping round the Sun\'s position: '+s.pc.search+' of 48.','warn']:['SLEWING','The mount is slewing to the Sun.','warn'];
 case'calibrating':return['CALIBRATING','Learning how the mount moves the Sun. Hands off.','warn'];
 case'centring':return s.stateText.startsWith('HOLDING')?['HOLDING','Centred and holding. Start your capture.','ok']:['CENTRING','Moving the Sun onto the target.','warn'];}
 if(s.pc.relocating)return['LOOKING FOR THE ASIAIR','No answer at its saved address, so searching this WiFi in case it changed'+(s.pc.relocPct>0?' ('+s.pc.relocPct+'%)':'')+'. It carries on by itself.','warn'];
 if(s.autoWait)return['FINDING THE SUN',s.autoNote||'Starting by itself once the mount is connected and the Sun is up.','warn'];
 if(mountBad(s))return['MOUNT NOT CONNECTED',s.pc.err+'. Check the '+(air?'ASIAIR WiFi':'mount')+' details under Mount, then try again.','bad'];
 // It stopped by itself: say why, until the next Find (a normal finish shows as DONE)
 if(s.stopWhy&&s.targetSet)return /^(Centred|Calibration saved)/.test(s.stopWhy)?['DONE',s.stopWhy,'ok']:['STOPPED',s.stopWhy,'bad'];
 if(!s.targetSet)return s.mc&&s.mc.st=='fail'?['MAIN CAMERA CHECK STOPPED',s.mc.msg,'bad']:['FIRST-TIME SETUP',pcm?(linkOk(s)?'Step 2 of 3: press Find the Sun.':(s.pc.sta.startsWith('joined')?'Step 1 of 3: find your mount (below).':'Step 1 of 3: connect to your WiFi (below).')):'Plug in the ST-4 lead, press Start, then GoTo the Sun.','warn'];
 return['READY',pcm?(s.cal.valid?'Press Find the Sun. It does the rest.':'Press Find the Sun. It does the rest; the first time it also learns how the mount moves (a minute or two).'):'Press Start, then GoTo the Sun.',''];}
function dur(t){const m=Math.floor(t/60);return m<60?m+' min':Math.floor(m/60)+' h '+(m%60)+' min';}
function beep(){navigator.vibrate&&navigator.vibrate([200,100,200]);if(!actx||document.hidden)return;
 try{const o=actx.createOscillator(),g=actx.createGain();o.frequency.value=880;g.gain.value=.2;o.connect(g);g.connect(actx.destination);o.start();o.stop(actx.currentTime+.4);}catch(e){}}
document.addEventListener('click',()=>{if(!actx)try{actx=new(window.AudioContext||window.webkitAudioContext)();}catch(e){}},{once:true});
function render(){if(st.safety===false&&safeLocal){if(Date.now()-safeAt>20000)safeLocal=0;  // the finder restarted since: ask again
  else if(Date.now()-safeSent>3000){safeSent=Date.now();cmd('safetyok');}}  // the finder missed it: send again
 $('safety').style.display=st.safety===false&&!safeLocal?'flex':'none';$('usebox').style.display=(st.safety!==false||safeLocal)&&st.useSet===false&&!useLocal?'flex':'none';const s=st,pcm=s.pc.drive>=1,air=s.pc.drive==2,indi=s.pc.drive==3,run=s.mode!='idle'&&s.mode!='error';
 const hw=s.hw||{st4:true,screen:s.screen,button:true},lk=linkOk(s);
 // Drive choices: ST-4 only when the relays are fitted (or already chosen)
 const dk=(hw.st4||s.pc.drive==0)?'1':'0';document.querySelectorAll('.drivesel').forEach(e=>{if(e.dataset.built==dk)return;e.dataset.built=dk;
  e.innerHTML='<option value="2">ASIAIR (WiFi)</option><option value="1">PC (ASCOM Alpaca)</option><option value="3">INDI (StellarMate, Astroberry, Ekos)</option>'+(dk=='1'?'<option value="0">ST-4 relays (add-on)</option>':'');});
 const [w,n,cls]=summary();$('word').textContent=w;$('next').textContent=n;$('stat').className=cls;
 if((w=='HOLDING'||(w=='SUN FOUND'&&!pcm))&&prevWord!=w)beep();prevWord=w;
 const stg=s.autoWait?0:!pcm||!run?-1:holding(s)?2:(s.mode=='finding'||s.mode=='waiting')?0:1;$('steps').hidden=stg<0;
 [...$('steps').children].forEach((e,i)=>e.className=i<stg||stg==2?'done':i==stg?'now':'');
 const sw=s.mode=='waiting'&&s.wait.seen&&!pcm,tp=s.capturing&&s.tcPct!=null&&s.tcPct>=0;$('prog').style.display=sw||tp?'block':'none';
 $('prog').firstChild.style.width=(tp?s.tcPct:Math.min(100,s.wait.stillS/3*100))+'%';
 const showErr=s.sun.found&&s.targetSet&&run&&(!pcm||holding(s));$('errbox').style.visibility=showErr?'':'hidden';$('errbox').style.display=s.targetSet&&run?'':'none';  // not running: the bar's text uses the full width
 $('err').textContent=showErr?(s.errArcmin<10?s.errArcmin.toFixed(1):s.errArcmin.toFixed(0))+'′':'–';
 $('errlbl').textContent=showErr?'off target':(!s.targetSet?'no target':run&&!s.sun.found?'no Sun':'');
 $('err').style.color=showErr&&s.errPx<=s.deadzone?'var(--ok)':'';
 $('hint').textContent=(!s.targetSet||s.mode=='error'||!s.camOk||s.exp=='nofilter'||s.mode=='waiting'||s.mode=='finding'||(pcm&&run))?'':(s.hint&&s.hint!=s.stateText?s.hint:'');
 // Main button
 const m=$('main');m.disabled=false;m.style.display='';
 const mb=(t,c,a)=>{m.textContent=t;m.className=c;m.dataset.act=a;};
 if(s.capturing)mb('Cancel','stop','stop');
 else if(!s.camOk)mb('Retry camera','main','retrycam');
 else if(run||s.autoWait)mb('Stop','stop','stop');  // waiting to start by itself: Stop skips it
 else if(s.exp=='nofilter'){mb('Check the filter first','main','');m.disabled=true;}
 else if(s.pc.relocating){mb('Looking for the ASIAIR…','main','');m.disabled=true;}
 else if(mountBad(s))mb('Try the mount again','main','pctest');
 else if(pcm&&!s.targetSet&&!lk){mb('Find the Sun','main','');m.style.display='none';}  // first-time setup: hidden until the mount is connected (step 1)
 else mb(pcm?'Find the Sun':'Start','main','start');
 // Live view: zoom in by itself while centring once the Sun is near the target, back out when it stops (a tap still changes it)
 // The 4x view is a quarter of the frame round the target: zoom once the Sun is well inside it, back out if it leaves
 const off=s.sun.found?Math.max(Math.abs(s.sun.x-s.target.x)/(s.w/8),Math.abs(s.sun.y-s.target.y)/(s.h/8)):9;
 const az=s.mode=='centring'&&off<(autoZ?0.9:0.6);if(az!==autoZ){autoZ=az;zoom=az?4:1;}
 $('calbtn').disabled=run||s.capturing||!s.camOk;$('tgtbtn').disabled=s.capturing||!s.targetSet||!s.camOk;$('redo').disabled=!s.targetSet||s.capturing;
 // First-time setup
 const mc0=s.mc||{},inSetup=!s.targetSet||!!mc0.hand||mc0.st=='hold'||mc0.st=='sub'||!!(mc0.offer&&run);$('setup').style.display=inSetup?'':'none';$('stnote').hidden=!(!s.targetSet&&!(s.mc&&s.mc.st=='fail'));document.body.classList.toggle('insetup',inSetup);
 $('mount').style.display=!s.targetSet&&!pcm?'none':'';
 // Mount folds away once the target is set (Nudge no longer needed); opens during setup or when the mount can't be reached
 const mo=!s.targetSet||mountBad(s);if(mo!==mOpen){mOpen=mo;$('mount').open=mo;}
 $('mountsum').textContent=(air?'ASIAIR':indi?'INDI':pcm?'PC':'ST-4')+(pcm?(s.pc.relocating?' · looking for it':lk?' · connected':' · not connected'):'');
 const E={ok:['ok','Brightness OK'],dim:['wait','A bit dim: exposure is adjusting'],bright:['wait','Too bright: exposure is adjusting'],
  nosun:['bad','No Sun yet'],nofilter:['bad','Overexposed at the shortest exposure: CHECK THE SOLAR FILTER']}[s.exp]||['wait',s.exp];
 const sOk=s.sun.found&&!s.sun.partial,bOk=s.exp=='ok'||s.exp=='dim';
 const li=(k,t)=>`<div class="chk ${k}">${k=='ok'?'✓':(k=='bad'?'✗':'…')} ${t}</div>`;
 $('s1h').textContent=pcm?'Connect to your WiFi':'Connect the mount';$('s1t').innerHTML=pcm?'<b>At home:</b> your home WiFi. <b>In the field:</b> the ASIAIR\'s or rig\'s hotspot.':'Plug the finder\'s ST-4 lead into the mount\'s guide port.';
 if(!pcm&&!s1Opened){s1Opened=1;$('s1hand').open=true;}$('s1net').style.display=pcm?'':'none';document.querySelectorAll('.s1host').forEach(e=>e.style.display=pcm?'':'none');

 const mc=s.mc||{},mcOn=mc.st=='hold'||mc.st=='sub',held=holding(s)||mcOn,mcOff=!!mc.offer&&run;
 $('s2t').textContent=pcm?'Solar filter on. Press Find the Sun. It slews there, searches, learns how your mount moves (the first time) and holds the Sun in the middle of the finder.'
  :'Solar filter on. Press Start, then GoTo the Sun with the mount. The finder takes over once it sees it, learns how the mount moves (the first time) and holds it.';
 const vis=!!s.visual;$('s4h').textContent=vis?'Centre it in your eyepiece':'Check with your main camera';if($('usesel')!==document.activeElement)$('usesel').value=vis?'1':'0';
 $('s4t').textContent=mcOn||mcOff||mc.st=='fail'||mc.hand?'':vis?'Once the finder holds the Sun, look in the eyepiece and answer whether the Sun is in view. No Sun, and it searches round for you, asking again at each step. Then centre it with the arrows and press Done.':air&&s.psram?'Once the finder holds the Sun, take a Preview in the ASIAIR app and press Save. The finder checks it: no Sun, and it searches round, asking for a Preview at each step; Sun off the middle, and it centres it. The mount moves by itself, so stay with it.'
  :air?'Once the finder holds the Sun, take a Preview in the ASIAIR app and answer whether the Sun is in it. No Sun, and it searches round for you, asking again at each step.'
  :'Once the finder holds the Sun, this asks whether the Sun is in your main camera\'s picture. No Sun, and it searches round for you, asking again at each step.';
 const showSub=air&&!vis&&mc.subs>0&&(mcOn||mc.st=='done'||mc.st=='fail');$('mcbox').style.display=mcOn||mcOff||mc.st=='fail'||mc.hand?'flex':'none';$('mchand').style.display=mc.hand?'':'none';$('mcsub').style.display=showSub?'':'none';
 $('mcmsg').textContent=mc.msg||(showSub?'Your last Preview: '+(mc.kind=='dark'?'no Sun in it.':mc.kind=='none'?'not read yet.':'the Sun is in it.'):'');$('mcask').style.display=mc.ask&&(!mc.auto||!!mc.err)?'':'none';$('mcdo').style.display=mc.ask&&mc.auto&&!mc.err&&!mc.shoot?'block':'none';$('mcdoh').textContent=mc.step||mc.move?'Next: take a new Preview':'';$('mcdo1').textContent=mc.step||mc.move?'Take another':'Take a';$('mcoffer').style.display=mcOff?'':'none';
 $('mcgo').style.display=!mcOn&&!mcOff&&!mc.hand&&holding(s)?'':'none';$('mcgo').textContent=mc.st=='fail'?'Check again':'Check now';$('mcstop').style.display=mcOn?'':'none';
 if(showSub&&mc.subs!==subSeen){subSeen=mc.subs;drawSub(mc);}
 // Later steps stay hidden until the one before is done (8 Dec 2026), so only the current step shows
 // Step states (8 Dec 2026): each step shows Done, Now or Next and one sentence saying where it stands.
 // Done steps fold to that sentence; Next steps show their title only; the current step shows everything.
 const step=(id,done,now,say,k,keep)=>{const e=$(id);e.className='step'+(done?' done':now?' now':' next');e.querySelector('.schip').textContent=done?'Done':now?'Now':'Next';
  const y=$(id+'say');y.textContent=done||now?say:'';
  const si=done||now?say.indexOf(' press Save.'):-1;if(si>=0){y.textContent=say.slice(0,si+7);y.insertAdjacentHTML('beforeend','<svg class="saveic" viewBox="0 0 24 24" aria-hidden="true"><path d="M8.5 4H6.5a2.5 2.5 0 0 0-2.5 2.5v11a2.5 2.5 0 0 0 2.5 2.5h11a2.5 2.5 0 0 0 2.5-2.5v-11A2.5 2.5 0 0 0 17.5 4h-2M12 2.5v11.5M8 10.5l4 4 4-4" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>');y.append(say.slice(si+7));}y.className='ssay '+(done?'ok':k);e.querySelector('.sbody').style.display=now||(done&&keep)?'':'none';};
 // One current step: the first one not done (the finder is focused before shipping, so no focus step)
 const d1=!pcm||lk,d2=held,wj=s.pc.sta.startsWith('joined'),onAp=!!s.pc.viaAp;
 const mname=air?'ASIAIR':indi?'INDI rig':'PC';
 const say1=!pcm?'ST-4 lead in the mount\'s guide port.':lk?mname+' connected'+(s.pc.ssid?' on '+s.pc.ssid:'')+'.'
  :!s.pc.ssid?'Choose your WiFi below, enter its password and press Save and join. It then finds your mount.':!wj?'Not on '+s.pc.ssid+' yet: check the name and password.'
  :s.pc.err?'On '+s.pc.ssid+', but the mount isn\'t connected: '+s.pc.err:'On '+s.pc.ssid+'. Looking for your mount…';
 const k1=!pcm||lk?'ok':(s.pc.err||(s.pc.ssid&&!wj&&s.pc.passSet))?'bad':'wait';
 const say2=held?'Holding the Sun in the middle of the finder.':s.exp=='nofilter'?'Too bright even at the shortest exposure: check the solar filter.'
  :s.mode=='finding'?'Finding the Sun…':s.mode=='waiting'?(pcm?'Waiting for the Sun to come into view…':'GoTo the Sun now.'):s.mode=='calibrating'?'Learning how the mount moves…':run?'Centring the Sun…'
  :sOk&&bOk?'Sun in view. Press '+(pcm?'Find the Sun':'Start')+'.':pcm?'Press Find the Sun: it slews there and searches.':'Press Start, then GoTo the Sun.';
 const k2=held?'ok':s.exp=='nofilter'?'bad':'wait';
 const say4=mcOff?'Saved. Centre it in your main camera?':s.targetSet&&!mc.hand&&!mcOn?(mc.bg&&run?(mc.shoot?'Saved. Taking a Preview to check the centring.':'Saved. Save a Preview and the finder checks the centring.'):'Saved.'):mc.st=='fail'?'No Sun found in your main camera.':mc.hand?'Centre it with the arrows, then press Done.'
  :mc.ask?(vis?'Is the Sun in the eyepiece?':mc.auto&&!mc.err?(mc.step?'Searching: the finder moved the scope (step '+mc.step+').':mc.move?'Centring: the finder moved the scope (move '+mc.move+').':mc.shoot?'Taking a Preview…':'Waiting for your Preview.'):'Is the Sun in your main camera\'s picture?'):mcOn?(vis?'Moving the scope…':air&&mc.st=='sub'?(mc.shoot?'Taking a Preview…':'Take a Preview in the ASIAIR app and press Save.'):'Checking your main camera…')
  :'Starting the check…';
 const k4=mcOff?'wait':s.targetSet&&!mc.hand&&!mcOn?'ok':mc.st=='fail'?'bad':'wait';
 // Step 1's WiFi list: scanned by itself the first time the step shows; the password box once a network is chosen
 // Once on the chosen WiFi (8 Dec 2026): the list folds away (Change WiFi brings it back) and the mount is looked for by itself, once per network
 const joined=pcm&&wj&&!lk&&!wifiChange;$('s1net').classList.toggle('joined',joined);$('s1t').style.display=joined?'none':'';
 if(pcm&&!s.targetSet&&wj&&!lk&&autoFind!==s.pc.ssid){autoFind=s.pc.ssid;const fb=document.querySelector('#s1net .findbtn');if(fb&&!fb.disabled)mountScan(fb);}
 // SolarFinder off (8 Dec 2026): with the phone on SolarFinder and the finder on the second network with the mount
 // linked, count down 30 s and turn it off, so the phone goes back to its usual WiFi (Keep it on: until power-up)
 const apShow=pcm&&onAp&&s.pc.apOn&&!s.pc.apStay&&lk&&!!s.pc.ip&&!apKept;$('apnote').style.display=apShow?'':'none';
 if(apShow){if(!apCd0)apCd0=Date.now();const left=Math.max(0,30-Math.floor((Date.now()-apCd0)/1000));$('apcd').textContent=left;
  document.querySelectorAll('.apnet').forEach(e=>e.textContent=s.pc.ssid);$('apip').textContent=s.pc.ip;if(!left)apOffBtn();}else apCd0=0;
 if(apGone)$('lost').textContent='SolarFinder WiFi is off. Put your phone on '+apGone[0]+', then open http://sft.local (or http://'+apGone[1]+').';
 if(pcm&&!d1&&!s.targetSet&&!wifiScanned&&!joined){const b=document.querySelector('.wifirow .nethd button');if(b)wifiScan(b);}
 markWifi(wifiPick||s.pc.ssid);
 step('s1',d1,!d1,say1,k1,!pcm);step('s2',d2,d1&&!d2,say2,k2);step('s4',s.targetSet&&!mc.hand&&!mcOn&&!mcOff,d2&&(!s.targetSet||mc.hand||mcOn||mcOff),say4,k4);
 // Framing (Target card)
 const fr=mc.st=='frame';$('frhint').textContent=mc.pic&&!vis?'(moves the Sun in your picture)':'(points the scope N, S, E, W)';
 document.querySelectorAll('.frgrid').forEach(g=>g.querySelectorAll('button').forEach((b,i)=>{b.textContent=mc.pic&&!vis?['↑','←','→','↓'][i]:['N','E','W','S'][i];b.disabled=!run||!s.targetSet;}));
 $('frsave').disabled=!fr;$('frundo').disabled=!fr;$('frmsg').textContent=fr?mc.msg:(run?'':'Press Find the Sun first: the mount follows each step.');
 $('mcagain').disabled=!s.camOk||mcOn;
 // Start by itself: only once set up, wireless routes, and confirmed on the explanation card
 const canAuto=pcm&&s.targetSet;$('autorow').style.display=canAuto?'':'none';
 $('autost').textContent=s.autoStart?'on':'off';$('autonote').textContent=s.autoStart&&s.autoNote?' · '+s.autoNote:'';
 document.querySelectorAll('.autosw').forEach(e=>e.checked=!!s.autoStart||!!autoAsking);
 $('autoask').style.display=canAuto&&autoAsking&&!s.autoStart?'':'none';
 $('autohint').style.display=canAuto&&(s.mode=='idle'||s.mode=='error')?'':'none';
 $('autosub').textContent=s.autoStart?(s.autoWait?'On: starts once the mount connects':'On: next time the mount connects'):'The mount finds the Sun when it connects';
 const aw=air?'As soon as the ASIAIR app connects the mount':indi?'As soon as the INDI rig answers (the finder connects the mount if needed)':'As soon as ASCOM Remote on the PC answers (the finder connects the mount if needed)';document.querySelectorAll('.autowhen').forEach(e=>e.textContent=aw);
 if(s.sharp>smax)smax=s.sharp;$('sharp').textContent=s.sharp;$('sharpmax').textContent=smax;$('sharpbar').style.width=(smax?100*s.sharp/smax:0)+'%';
 // Mount
 $('pcset').style.display=pcm?'':'none';
 $('pcintro').textContent=air?'The finder joins the ASIAIR\'s hotspot, or the home WiFi the ASIAIR is on, and moves the mount through it. Not while the ASIAIR is guiding.':indi?'The rig runs INDI with the mount\'s driver (start the Ekos profile). Ekos can stay connected. Not while it is guiding.':'The PC runs ASCOM Remote with the mount\'s driver.';
 const T=(c,t)=>document.querySelectorAll(c).forEach(e=>e.textContent=t);
  T('.hostl',air?'ASIAIR address':indi?'Rig address':'PC address');T('.hoste',air?'Blank on the ASIAIR\'s hotspot. On home WiFi: its address':indi?'e.g. stellarmate.local or 192.168.1.20':'Blank: find it automatically');
 T('.ssidl','WiFi to join');T('.sside',s.pc.link&&lk?(air?'The ASIAIR\'s hotspot, or your home WiFi':indi?'The rig\'s hotspot, or your home WiFi':'The PC\'s network or hotspot'):'The mount\'s hotspot, or your home WiFi');T('.passl','WiFi password');
 $('netsum').textContent=air?'Network and ASIAIR address':indi?'Network and rig address':'Network and PC address';
 document.querySelectorAll('[data-k=ahost]').forEach(e=>e.placeholder=indi?'needed':'automatic');
 $('aportl').style.display=$('adevl').style.display=air||indi?'none':'';$('st4set').style.display=pcm?'none':'';$('relay').style.display=pcm||!hw.st4?'none':'';
 $('sta').textContent=staText(s);$('link').textContent=s.pc.link;$('pcerr').textContent=s.pc.err;
 document.querySelectorAll('[data-pc]').forEach(e=>{if(e!==document.activeElement)e.value=s.pc[e.dataset.pc];});
 // Settings
 if(s.frameSizes&&$('frsel').options.length!==s.frameSizes.length)$('frsel').innerHTML=s.frameSizes.map((n,i)=>'<option value="'+i+'">'+n.replace('x',' × ')+'</option>').join('');
 const ex={raonly:s.raOnly?1:0,frame:s.frameSize,decbl:s.decBl,use:s.visual?1:0,voice:s.voice&&s.voice.on?1:0,voicevol:s.voice?s.voice.vol:22,relay:s.relay||''};
 $('relayrow').style.display=$('keyrow').style.display=s.pc&&s.pc.drive==2?'':'none';$('keyst').textContent=s.airKey?'(loaded)':'(none)';$('exprow').style.display=s.pc&&s.pc.drive==2&&s.airKey&&s.sunExpUs?'':'none';$('expv').textContent=s.sunExpUs?(s.sunExpUs>=1e5?(s.sunExpUs/1e6).toFixed(2)+' s':(s.sunExpUs/1e3).toPrecision(3)+' ms'):'';$('keyrm').style.display=s.airKey?'':'none';
 $('voicerow').style.display=s.voice&&s.voice.hw?'':'none';
 document.querySelectorAll('#cfg [data-k]').forEach(e=>{if(e===document.activeElement)return;const k=e.dataset.k,v=k in s.cfg?s.cfg[k]:ex[k];if(e.type=='checkbox')e.checked=!!v;else e.value=v;});
 const am=px=>(px*s.arcsecPerPx/60).toFixed(1)+'′ on the sky';$('dzeq').textContent=am(s.cfg.deadzone);$('cteq').textContent=am(s.cfg.caltarget);
 $('scr').textContent=s.screen?'Screen found':'No screen found';
 document.querySelectorAll('.scrrow').forEach(e=>e.style.display=hw.screen?'':'none');$('casescr').style.display=hw.screen?'':'none';
 ['aec','gain'].forEach(k=>{const e=document.querySelector('#cfg [data-k='+k+']');e.disabled=!!s.cfg.autoexp;e.closest('label').style.opacity=s.cfg.autoexp?.5:'';});
 // Tools
 const lg=$('log'),atEnd=lg.scrollTop+lg.clientHeight>=lg.scrollHeight-4;lg.textContent=s.log.join('\n');if(atEnd)lg.scrollTop=lg.scrollHeight;$('fw').textContent=s.fw;
 $('temprow').style.display=s.temp?'':'none';if(s.temp)$('tempv').textContent=Math.round(s.temp.c)+' °C (highest '+Math.round(s.temp.max)+' °C)';
 $('hot').textContent=s.temp&&s.temp.c>=s.temp.hot?'The finder is getting hot ('+Math.round(s.temp.c)+' °C): shade the case.':'';$('retry').style.display=s.camOk?'none':'';
 const su=s.sun;$('info').textContent=(su.found?`Sun at ${su.x.toFixed(1)}, ${su.y.toFixed(1)}, ${su.d.toFixed(1)} px across (expected ${s.expDiam.toFixed(1)}). Error ${s.errPx.toFixed(2)} px. `:'Sun not detected. ')
  +`Peak ${su.peak}, background ${su.bg}. ${s.sensor}, ${s.cfg.focal} mm lens, ${s.arcsecPerPx.toFixed(0)}″ per px. Exposure ${s.cfg.aec}, gain ${s.cfg.gain}. `
  +(s.cal.valid?`Calibration: RA ${s.cal.raSid.toFixed(2)}×, DEC ${s.cal.decSid.toFixed(2)}× sidereal. `:'Not calibrated. ')+`Free memory ${(s.heap/1024).toFixed(0)} KB (largest block ${(s.largest/1024).toFixed(0)} KB).`;
 topH();draw();}
async function poll(){try{const r=await fetch('/status',{cache:'no-store'});st=await r.json();lastOk=Date.now();$('lost').style.display='none';$('stat').style.opacity='';document.body.classList.remove('lost');render();}
 catch(e){console.warn(e);if(Date.now()-lastOk>2500){$('lost').style.display='block';$('stat').style.opacity=.45;document.body.classList.add('lost');topH();}}}
// Once confirmed here it stays hidden, even if a status read already on its way still says not confirmed (8 Dec 2026:
// the notice came back, and the second tap landed on the WiFi list underneath).
let useLocal=0;function useSet(v){useLocal=1;$('usebox').style.display='none';setField('use',v);}
let safeLocal=0,safeSent=0,safeAt=0;function safeOk(){safeLocal=1;safeAt=safeSent=Date.now();st.safety=true;$('safety').style.display='none';cmd('safetyok');}
function cmd(c){return fetch('/cmd?do='+c,{method:'POST'}).then(poll).catch(()=>{});}
function airKeySend(t){return fetch('/airkey',{method:'POST',headers:{'Content-Type':'text/plain'},body:t}).then(r=>r.text().then(m=>{if(!r.ok)alert(m);})).then(poll).catch(()=>alert('The finder didn\'t answer.'));}
function airKeyUp(f){const x=f.files&&f.files[0];f.value='';if(!x)return;if(x.size>4000){alert('That file is too big for a key (.pem).');return;}x.text().then(airKeySend);}
let autoAsking=0;
function autoAsk(on){autoAsking=on;render();if(on)$('autoask').scrollIntoView({block:'center'});}
function autoSet(on){autoAsking=0;cmd('autostart&on='+on);}
function autoSw(e){if(e.checked){if(!st.autoStart)autoAsk(1);}else{autoAsking=0;if(st.autoStart)autoSet(0);else render();}}
function frame(b){cmd('frame&dir='+b.dataset.d+'&arcmin='+b.parentNode.querySelector('.frstep').value);}
// The main camera's last sub, small, with the disc found in it
function drawSub(mc){fetch('/mainsub',{cache:'no-store'}).then(r=>r.ok?r.arrayBuffer():null).then(b=>{if(!b)return;const d=new Uint8Array(b),w=d[0]|d[1]<<8,h=d[2]|d[3]<<8;
 const c=$('mcsub');c.width=w;c.height=h;const x=c.getContext('2d'),im=x.createImageData(w,h);
 for(let i=0;i<w*h;i++){const v=d[4+i];im.data[i*4]=v;im.data[i*4+1]=v*.75;im.data[i*4+2]=v*.4;im.data[i*4+3]=255;}x.putImageData(im,0,0);
 const k=w/mc.w;x.strokeStyle='rgba(255,255,255,.6)';x.beginPath();x.moveTo(w/2-6,h/2);x.lineTo(w/2+6,h/2);x.moveTo(w/2,h/2-6);x.lineTo(w/2,h/2+6);x.stroke();
 if(mc.r>0){x.strokeStyle='#5fd38a';x.beginPath();x.arc(mc.cx*k,mc.cy*k,mc.r*k,0,7);x.stroke();}}).catch(()=>{});}
function mainBtn(){const a=$('main').dataset.act;if(!st||!a)return;
 if(a=='start'&&st.pc.drive>=1){const d=new Date().toDateString();let k='';try{k=localStorage.getItem('sfFilter')}catch(e){}
  if(k!==d){if(!confirm('Is the solar filter on the main scope?\n\nFind turns the scope to the Sun. (Asked once a day.)'))return;try{localStorage.setItem('sfFilter',d)}catch(e){}}}
 cmd(a);}
// ---- Mount step helpers: pick a WiFi network, find the ASIAIR (Scan.ino) ----
const esc=t=>String(t).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const wait=ms=>new Promise(r=>setTimeout(r,ms));
async function scanRun(what,b,show){const box=b.closest('.pickrow').querySelector('.pick');box.hidden=false;b.disabled=true;
 const msg=(t,bad)=>box.innerHTML='<div class="small" style="color:var('+(bad?'--alert':'--text-2')+')">'+t+'</div>';msg('Looking…');
 try{let r=await(await fetch('/scan?what='+what+'&start=1',{method:'POST'})).json();
  for(let i=0;i<60&&r.busy;i++){await wait(800);r=await(await fetch('/scan?what='+what,{cache:'no-store'})).json();if(r.busy&&r.pct!=null)msg('Looking on '+esc(r.net)+'… '+r.pct+'%');}
  if(r.err)msg(esc(r.err),1);else show(box,r,msg);}
 catch(e){msg('No answer from the finder. Try again.',1);}b.disabled=false;}
function setField(k,v){document.querySelectorAll('[data-k='+k+']').forEach(e=>e.value=v);return fetch('/set?'+k+'='+encodeURIComponent(v),{method:'POST'}).then(poll);}
function wifiScan(b){wifiScanned=1;$('passhome').after($('passrow'));return scanRun('wifi',b,(box,r,msg)=>{if(!r.items.length)return msg('No networks found. Press Search again, or type the name under \'Set the mount type and address by hand\'.',1);
 const sig=d=>d>=-55?'strong':d>=-67?'good':d>=-78?'weak':'very weak';
 box.innerHTML=r.items.map(n=>'<button data-v="'+esc(n.ssid)+'" data-lock="'+(n.lock?1:0)+'"><span>'+esc(n.ssid)+'</span><span class="sg">'+sig(n.rssi)+(n.lock?' · password':'')+'</span></button>').join('');
 box.querySelectorAll('button').forEach(x=>x.onclick=()=>{wifiPick=x.dataset.v;markWifi(x.dataset.v);const i=$('passrow').querySelector('.wpass');if(x.dataset.lock=='1')i.focus();});markWifi(wifiPick||st.pc.ssid);});}
let wifiScanned=0,wifiPick='',wifiChange=0,autoFind='';
let apCd0=0,apKept=0,apGone=null;
function apOffBtn(){if(apGone)return;apGone=[st.pc.ssid,st.pc.ip];cmd('apoff');}
function apKeepBtn(){apKept=1;cmd('apkeep');}
// The chosen network's row turns into its password box (8 Dec 2026). Moved only when it isn't already there, so typing isn't interrupted.
function markWifi(v){const pr=$('passrow');let hit=null;document.querySelectorAll('.wifirow .pick button').forEach(b=>{const on=b.dataset.v===v;b.classList.toggle('sel',on);b.style.display=on?'none':'';if(on)hit=b;});
 const at=hit||$('passhome');if(pr.previousElementSibling!==at)at.after(pr);
 pr.style.display=v?'':'none';pr.querySelector('.passl1').textContent=hit?v+(hit.dataset.lock=='0'?' · no password needed':''):v?'Password for '+v:'WiFi password';pr.querySelector('.wpass').placeholder=hit?'Password':'unchanged';
 const open=hit&&hit.dataset.lock=='0';pr.querySelector('.wpass').style.display=open?'none':'';pr.querySelector('.wsave').textContent=open?'Use this network':v&&v===st.pc.ssid?'Save':'Save and join';}
const KIND={1:'PC (ASCOM)',2:'ASIAIR',3:'INDI rig'};
function useMount(m){const host=m.kind==2&&m.gw?'':m.addr;let q='drive='+m.kind+'&ahost='+encodeURIComponent(host);if(m.kind==1)q+='&aport='+m.port;
 document.querySelectorAll('[data-k=ahost]').forEach(e=>e.value=host);return fetch('/set?'+q,{method:'POST'}).then(poll).then(()=>cmd('pctest'));}
function mountScan(b){return scanRun('mounts',b,(box,r,msg)=>{if(!r.items.length)return msg('No mount found on '+esc(r.net)+'. Is the ASIAIR, rig or PC switched on and on this WiFi? You can also set it by hand below.',1);
 const lab=m=>KIND[m.kind]+' at '+esc(m.addr)+(m.kind==1&&m.port!=11111?':'+m.port:'');
 if(r.items.length==1){msg('Found '+lab(r.items[0])+'. Testing it…');useMount(r.items[0]);return;}
 box.innerHTML='<div class="small mut">More than one found: tap yours.</div>'+r.items.map((m,i)=>'<button data-i="'+i+'"><span>'+esc(m.addr)+(m.kind==1&&m.port!=11111?':'+m.port:'')+'</span><span class="sg">'+KIND[m.kind]+(m.gw?' · hotspot':'')+'</span></button>').join('');
 box.querySelectorAll('button').forEach(x=>x.onclick=()=>{const m=r.items[x.dataset.i];msg(lab(m)+': testing it…');useMount(m);});});}
function staText(s){const p=s.pc;if(!p.ssid)return'No WiFi name set';return p.sta.startsWith('joined')?'Joined '+p.ssid+'. On it, open http://sft.local':'Not joined '+p.ssid+' yet: check the name and password';}
function setTarget(){if(confirm('Replace the saved target with where the Sun is now? Only do this with the Sun centred in your main camera.'))cmd('settarget');}
function upd(){const f=$('fwfile').files[0];if(!f){$('updmsg').textContent='Choose the .bin file first.';return;}
 if(!confirm('Stop the finder and install '+f.name+'?'))return;const fd=new FormData();fd.append('fw',f,f.name);
 const x=new XMLHttpRequest();x.open('POST','/update');
 x.upload.onprogress=e=>{if(e.lengthComputable)$('updmsg').textContent='Uploading '+Math.round(100*e.loaded/e.total)+'%';};
 x.onload=()=>{$('updmsg').textContent=x.responseText;if(x.status==200)setTimeout(()=>location.reload(),12000);};
 x.onerror=()=>{$('updmsg').textContent='Upload failed (connection lost).';};x.send(fd);}
function btn(h){fetch('/cmd?do=btn&hold='+h,{method:'POST'}).then(()=>setTimeout(drawOled,150));}
function drawOled(){if(!$('tools').open||!st||!(st.hw?st.hw.screen:true))return;fetch('/screen').then(r=>r.ok?r.arrayBuffer():null).then(b=>{if(!b||b.byteLength<1024)return;const d=new Uint8Array(b);
 const x=$('oled').getContext('2d'),im=x.createImageData(128,64);
 for(let p=0;p<8;p++)for(let i=0;i<128;i++){const v=d[p*128+i];for(let k=0;k<8;k++){const o=((p*8+k)*128+i)*4,on=(v>>k)&1;
  im.data[o]=on?150:0;im.data[o+1]=on?220:0;im.data[o+2]=on?255:0;im.data[o+3]=255;}}
 x.putImageData(im,0,0);}).catch(()=>{});}
function pulse(d){fetch('/cmd?do=pulse&dir='+d+'&ms=3000',{method:'POST'}).then(poll);}
function nudge(d){fetch('/cmd?do=nudge&dir='+d+'&arcmin='+$('nstep').value,{method:'POST'}).then(poll);}
function savePass(b){const i=b.parentNode.querySelector('.wpass'),pk=b.closest('#passrow')?wifiPick:'';
 fetch('/set?'+(pk?'wssid='+encodeURIComponent(pk)+'&':'')+'wpass='+encodeURIComponent(i.value),{method:'POST'}).then(()=>{i.value='';if(pk){document.querySelectorAll('[data-k=wssid]').forEach(e=>e.value=pk);wifiPick='';wifiChange=0;}poll();});}
fetch('/cmd?do=time&t='+Date.now(),{method:'POST'}).catch(()=>{});
document.querySelectorAll('[data-k]').forEach(e=>e.addEventListener('change',()=>{const v=e.type=='checkbox'?(e.checked?1:0):e.value;
 fetch('/set?'+e.dataset.k+'='+encodeURIComponent(v),{method:'POST'}).then(poll);}));
topH();poll();loadImg();setInterval(poll,500);setInterval(drawOled,300);
</script></body></html>)HTML";
