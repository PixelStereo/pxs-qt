#pragma once

#include <pxs/ThemeColors.h>

#include <QByteArray>

namespace pxs::control_shell {

inline constexpr char kStyle[] = R"CSS(
:root { color-scheme: dark; --bg:#121215; --panel:#1c1c21; --panel2:#25252b; --line:#31313a; --text:#ececf0; --dim:#8a8a94; --acc:@accent; --ok:#46c46a; --bad:#e5564a; }
* { box-sizing:border-box; }
[hidden] { display:none !important; }
html, body { height:100%; margin:0; background:var(--bg); color:var(--text); font:13px/1.3 -apple-system, system-ui, "Segoe UI", sans-serif; overflow:hidden; }
#app { display:flex; height:100%; }
#side { width:340px; min-width:200px; max-width:70vw; display:flex; flex-direction:column; border-right:1px solid var(--line); background:var(--panel); }
#grip { width:5px; margin-left:-3px; cursor:col-resize; z-index:3; }
#grip:hover, #grip.on { background:var(--acc); opacity:.5; }
#main { flex:1; min-width:0; position:relative; }
#frame { position:absolute; inset:0; width:100%; height:100%; border:0; background:var(--bg); }
body.resizing #frame { pointer-events:none; }
body.nosb #side, body.nosb #grip { display:none; }
#float { position:absolute; left:8px; top:8px; z-index:5; display:flex; gap:6px; opacity:.35; transition:opacity .15s; }
#float:hover { opacity:1; }
#float button { width:30px; height:30px; padding:0; border-radius:8px; background:var(--panel2); border:1px solid var(--line); color:var(--text); font-size:15px; cursor:pointer; }
body:not(.nosb) #float { left:auto; right:8px; top:auto; bottom:8px; }
.bar { display:flex; flex-wrap:wrap; align-items:center; padding:8px 10px; border-bottom:1px solid var(--line); gap:6px; }
.bar h1 { flex:1; margin:0; font-size:15px; font-weight:600; letter-spacing:.02em; }
.bar .dot { width:8px; height:8px; border-radius:50%; background:var(--bad); }
.bar .dot.ok { background:var(--ok); }
button, .btn { font:inherit; color:var(--text); background:var(--panel2); border:1px solid var(--line); border-radius:7px; padding:5px 10px; cursor:pointer; }
button:hover { border-color:var(--acc); }
button.on { background:var(--acc); border-color:var(--acc); color:#06222a; font-weight:600; }
#find { margin:8px 10px; padding:6px 9px; font:inherit; color:var(--text); background:var(--bg); border:1px solid var(--line); border-radius:7px; outline:none; }
#find:focus { border-color:var(--acc); }
#tree { flex:1; overflow:auto; padding:0 0 12px; -webkit-user-select:none; user-select:none; }
.row { display:flex; align-items:center; height:24px; padding-right:8px; white-space:nowrap; cursor:default; }
.row:hover { background:var(--panel2); }
.row.sel { background:#1d3a42; }
.row .arrow { width:16px; text-align:center; color:var(--dim); font-size:10px; flex:none; }
.row .name { overflow:hidden; text-overflow:ellipsis; flex:1; }
.row .ty { color:var(--dim); font-size:11px; margin-left:8px; font-family:ui-monospace, Menlo, monospace; }
.row.dev { height:28px; font-weight:600; }
.row.dev .st { width:7px; height:7px; border-radius:50%; margin-right:7px; background:var(--dim); flex:none; }
.row.dev .st.ready { background:var(--ok); } .row.dev .st.failed { background:var(--bad); } .row.dev .st.connecting { background:@warn; }
.row.dead .name { color:var(--dim); }
.row .act { margin-left:6px; padding:0 4px; color:var(--dim); cursor:pointer; flex:none; visibility:hidden; }
.row:hover .act { visibility:visible; } .row .act:hover { color:var(--text); }
.row.add .name { color:var(--acc); }
#dlg select, #dlg .two { margin:8px 0 0; } #dlg .two { display:flex; gap:8px; } #dlg .two input { margin-bottom:12px; }
#dlg .near { max-height:150px; overflow:auto; margin:4px 0 10px; border:1px solid var(--line); border-radius:7px; }
#dlg .near div { padding:5px 8px; cursor:pointer; } #dlg .near div:hover { background:var(--panel2); } #dlg .near small { color:var(--dim); }
.row.ro .name { color:var(--dim); }
.note { color:var(--dim); padding:10px 14px; line-height:1.5; }
#status { padding:6px 10px; border-top:1px solid var(--line); color:var(--dim); min-height:28px; font-size:12px; }
#menu { position:fixed; z-index:20; min-width:190px; background:var(--panel2); border:1px solid var(--line); border-radius:9px; padding:4px; box-shadow:0 8px 24px #0009; }
#menu div { padding:6px 12px; border-radius:6px; cursor:default; white-space:nowrap; }
#menu div:hover { background:var(--acc); color:#06222a; }
#menu .sep { height:1px; margin:4px 0; padding:0; background:var(--line); }
#menu .head { color:var(--dim); font-size:11px; padding:4px 12px; }
#menu .head:hover { background:none; color:var(--dim); }
#dlg { position:fixed; inset:0; z-index:30; background:#0009; display:flex; align-items:center; justify-content:center; }
#dlg form { background:var(--panel); border:1px solid var(--line); border-radius:12px; padding:18px; width:320px; }
#dlg input { width:100%; margin:8px 0 12px; padding:8px; font:inherit; color:var(--text); background:var(--bg); border:1px solid var(--line); border-radius:7px; }
#dlg .acts { text-align:right; }
)CSS";

inline QByteArray style() { return QByteArray(kStyle).replace("@accent", defaultAccentHex).replace("@warn", defaultWarnHex); }

} // namespace pxs::control_shell
