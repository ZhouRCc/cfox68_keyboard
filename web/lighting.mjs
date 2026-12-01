import { caps } from "./layout.mjs";
import { filter } from "./keymap.mjs?rev=ram-2";
import { LightingSession, defaultLights, groupOffset, groupColor, keyColor, overridden, setKey, hex, toRgb, toHsv } from "./lighting-model.mjs?rev=ram-2";

const el = id => document.getElementById(id);
const buttons = [], legends = [], channels = [], selected = new Set();
let target = "all", sample = 0, draft = defaultLights(), baseline = draft.slice();
let hsv = [0,0,1], session, locked = false, timer = 0, flight;
const status = message => el("status").textContent = message;
function connection(message, connected=false) {
    el("connection").textContent = message;
    el("connection").dataset.connected = connected;
}
const groups = () => target === "all" ? [0,1] : [target === "base" ? 1 : 0];
const color = () => target === "keys" ? keyColor(draft,sample) : groupColor(draft,groups()[0]);
const equal = (a,b) => a.every((n,i)=>n===b[i]);

for (const row of caps) {
    const line = document.createElement("div");
    line.className = "keyrow";
    for (const cap of row.filter(Boolean)) {
        const i = buttons.length, button = document.createElement("button");
        const name = document.createElement("small");
        name.textContent = cap;
        button.append(name);
        button.className = "keycap" + (cap === "Space" ? " space" : ["Shift","Enter","Backspace","Caps","Tab"].includes(cap) ? " wide" : "");
        button.onclick = event => {
            const multiple = el("multi").checked || event.ctrlKey || event.metaKey;
            if (!multiple) selected.clear();
            if (multiple && selected.has(i)) selected.delete(i);
            else selected.add(i);
            target = selected.size ? "keys" : "axis";
            sample = selected.has(i) ? i : [...selected].at(-1);
            sync();
        };
        buttons.push(button);
        legends.push(cap);
        line.append(button);
    }
    el("board").append(line);
}
for (let i=0; i<6; ++i) el("under").append(document.createElement("i"));
document.querySelectorAll("[data-target]").forEach(button => button.onclick = () => {
    target = button.dataset.target;
    selected.clear();
    sync();
});

for (const [i, channel] of ["R","G","B"].entries()) {
    const label = document.createElement("label");
    label.className = "channel";
    label.append(channel);
    const range = document.createElement("input"), number = document.createElement("input");
    range.type = "range";
    number.type = "number";
    for (const input of [range,number]) {
        input.min = 0; input.max = 255; input.step = 1;
        input.setAttribute("aria-label",channel+(input===range ? " 滑条" : " 数值"));
        label.append(input);
        input.oninput = () => {
            if (!input.value || !Number.isInteger(input.valueAsNumber)) return;
            const rgb = Array.from(color());
            rgb[i] = Math.min(255, Math.max(0,input.valueAsNumber));
            paint(rgb);
        };
        input.onblur = () => sync();
    }
    el("channels").append(label);
    channels.push([range,number]);
}
function sync(keepHsv=false) {
    const rgb = color();
    if (!keepHsv) hsv = toHsv(rgb,hsv[0]);
    buttons.forEach((button,i) => {
        button.style.setProperty("--led",draft[0] ? hex(keyColor(draft,i)) : "transparent");
        button.dataset.override = overridden(draft,i);
        button.setAttribute("aria-pressed",target==="keys" && selected.has(i));
        button.title = legends[i]+" · "+hex(keyColor(draft,i))+(overridden(draft,i) ? " · 独立色" : " · 跟随组色");
    });
    const axisOn = Boolean(draft[groupOffset(0)]), baseOn = Boolean(draft[groupOffset(1)]);
    el("under").style.setProperty("--led",baseOn ? hex(groupColor(draft,1)) : "transparent");
    el("axis-on").checked = axisOn;
    el("base-on").checked = baseOn;
    el("all-on").disabled = axisOn && baseOn;
    el("all-off").disabled = !axisOn && !baseOn;
    document.querySelectorAll("[data-target]").forEach(b=>b.setAttribute("aria-pressed",b.dataset.target===target));
    el("scope").textContent = target==="keys" ? "已选 "+selected.size+" 键 · "+[...selected].map(i=>legends[i]).join("、") :
        ({all:"全部灯",axis:"轴灯组",base:"底灯组"})[target];
    const perKey = target==="keys";
    el("group-settings").hidden = perKey;
    el("press").disabled = el("press").hidden = target!=="axis";
    const modes = groups().map(g=>draft[groupOffset(g)+1]);
    el("mode").value = modes.every(n=>n===modes[0]) ? modes[0] : "";
    el("inherit").disabled = !perKey || ![...selected].some(i=>overridden(draft,i));
    el("clear").disabled = !buttons.some((_,i)=>overridden(draft,i));
    el("hex").value = hex(rgb);
    el("hex").setCustomValidity("");
    el("swatch").style.background = hex(rgb);
    channels.forEach((pair,i)=>pair.forEach(input=>input.value=rgb[i]));
    el("value").value = Math.round(hsv[2]*100);
    el("vnum").value = el("value").value+"%";
    const angle = hsv[0]*Math.PI/180;
    el("marker").style.left = 50+50*hsv[1]*Math.cos(angle)+"%";
    el("marker").style.top = 50+50*hsv[1]*Math.sin(angle)+"%";
    const mixed = perKey ? [...selected].some(i=>!equal(rgb,keyColor(draft,i))) :
        target==="all" && !equal(rgb,groupColor(draft,1));
    el("color-note").textContent = mixed ? "所选目标颜色不同，调色将统一它们的基础色。" :
        perKey ? "点击物理键读取原色，多选后可同时设置颜色。" : "组色会应用到所有跟随该组的灯，带圆点的轴灯保留独立色。";
    el("controls").disabled = locked;
    el("connect").disabled = locked || !!session || !navigator.hid;
    el("ram").disabled = locked || !session;
    el("save").disabled = locked || !session;
    el("undo").disabled = locked || equal(draft,baseline);
}
function paint(rgb,keepHsv=false) {
    if (target==="keys") selected.forEach(i=>setKey(draft,i,rgb));
    else groups().forEach(g=>draft.set(rgb,groupOffset(g)+2));
    changed(keepHsv);
}
function changed(keepHsv=false) {
    sync(keepHsv);
    status(session ? "正在预览 · 尚未保存" : "离线试色 · 连接将载入键盘配置");
    schedule();
}
function schedule() {
    if (!session || locked || timer || flight) return;
    timer = setTimeout(() => {
        timer = 0;
        const s = session, snapshot = draft.slice();
        flight = s.publish(snapshot).then(()=>{
            if (!locked && session===s && equal(snapshot,draft))
                status("RAM 预览已同步 · 尚未写入 Flash");
        }).catch(err=>lost(s,err.message)).finally(()=>{
            flight = undefined;
            if (s===session && !equal(snapshot,draft)) schedule();
        });
    }, 32);
}
function lost(s,reason) {
    if (s!==session) return;
    clearTimeout(timer); timer=0;
    session=undefined;
    connection("连接已断开");
    s.device.close().catch(()=>{});
    status(reason+"，请重新连接读取键盘。");
    sync();
}
function setPower(targets, on) {
    for (const group of targets) draft[groupOffset(group)] = Number(on);
    changed();
}
el("all-off").onclick = () => setPower([0,1], false);
el("all-on").onclick = () => setPower([0,1], true);
el("axis-on").onchange = event => setPower([0], event.target.checked);
el("base-on").onchange = event => setPower([1], event.target.checked);
el("mode").onchange = () => {
    groups().forEach(g=>draft[groupOffset(g)+1]=Number(el("mode").value));
    changed();
};
el("inherit").onclick = () => { selected.forEach(i=>setKey(draft,i,null)); changed(); };
el("clear").onclick = () => { buttons.forEach((_,i)=>setKey(draft,i,null)); changed(); };
el("hex").onchange = () => {
    const match = /^#?([0-9a-f]{6})$/i.exec(el("hex").value.trim());
    if (match) paint(match[1].match(/../g).map(x=>parseInt(x,16)));
    else {
        el("hex").setCustomValidity("请输入六位十六进制颜色，例如 #FF8040");
        el("hex").reportValidity();
    }
};
el("hex").onkeydown = e => { if (e.key==="Enter") el("hex").blur(); };
el("drop").disabled = !window.EyeDropper;
if (el("drop").disabled) el("drop").title = "当前浏览器未提供屏幕取色";
el("drop").onclick = async () => {
    try {
        const {sRGBHex} = await new EyeDropper().open();
        paint(sRGBHex.slice(1).match(/../g).map(x=>parseInt(x,16)));
    } catch (err) { if (err.name!=="AbortError") status(err.message); }
};

const wheel = el("wheel"), canvas = wheel.firstElementChild;
const ctx = canvas.getContext("2d");
const pixels = ctx.createImageData(canvas.width,canvas.height);
for (let y=0; y<canvas.height; y++) for (let x=0; x<canvas.width; x++) {
    const dx=(x+.5)*2/canvas.width-1, dy=(y+.5)*2/canvas.height-1, s=Math.hypot(dx,dy);
    if (s<=1) pixels.data.set([...toRgb((Math.atan2(dy,dx)*180/Math.PI+360)%360,s,1),255],4*(y*canvas.width+x));
}
ctx.putImageData(pixels,0,0);
function pick(event) {
    const rect=wheel.getBoundingClientRect();
    const dx=(event.clientX-rect.left)/rect.width*2-1, dy=(event.clientY-rect.top)/rect.height*2-1;
    hsv[0]=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
    hsv[1]=Math.min(1,Math.hypot(dx,dy));
    paint(toRgb(...hsv),true);
}
wheel.onpointerdown = event => {
    if (locked || !event.isPrimary || event.button!==0) return;
    wheel.setPointerCapture(event.pointerId);
    pick(event);
};
wheel.onpointermove = event => { if (!locked && wheel.hasPointerCapture(event.pointerId)) pick(event); };
wheel.onkeydown = event => {
    if (locked || !["ArrowLeft","ArrowRight","ArrowUp","ArrowDown"].includes(event.key)) return;
    event.preventDefault();
    if (event.key==="ArrowLeft" || event.key==="ArrowRight")
        hsv[0]=(hsv[0]+(event.key==="ArrowLeft"?359:1))%360;
    else hsv[1]=Math.max(0,Math.min(1,hsv[1]+(event.key==="ArrowUp" ? 0.02 : -0.02)));
    paint(toRgb(...hsv),true);
};
el("value").oninput = () => { hsv[2]=Number(el("value").value)/100; paint(toRgb(...hsv),true); };

el("connect").onclick = async () => {
    locked=true;
    sync();
    connection("正在选择键盘…");
    status("请在设备选择框中选中正常模式的键盘，再点连接。");
    let s;
    try {
        const [device] = await navigator.hid.requestDevice({filters:[filter]});
        if (!device) throw new Error("未选择设备。灯效设置需要正常打字模式；若键盘在 DFU，可按 Esc 退出。");
        s = new LightingSession(device);
        connection("正在读取键盘…");
        status("已选择设备，正在检查灯效协议并读取配置。");
        draft = await s.start();
        session=s;
        baseline=draft.slice();
        connection(`已连接 · cfox68 · 灯效 v${s.lightingVersion}`,true);
        status("已读取键盘灯效 · 调色实时预览");
    } catch (err) {
        if (s?.device.opened) await s.device.close().catch(()=>{});
        connection("未连接");
        status("连接失败：" + err.message);
    } finally { locked=false; sync(); }
};
async function finish(action) {
    locked=true;
    clearTimeout(timer); timer=0;
    sync();
    const s=session;
    try {
        await flight;
        if (s && session!==s) return;
        if (action==="flash") {
            status("正在保存到 Flash…");
            await s.publish(draft.slice(),"flash");
            if (session!==s) return;
            baseline=draft.slice();
            status("键盘已确认写入 Flash，断电后保留");
        } else if (action==="ram") {
            status("正在应用到 RAM…");
            await s.publish(draft.slice(),"ram");
            if (session===s) status("键盘已确认应用到 RAM，重启后恢复 Flash 设置");
        } else {
            draft = s ? await s.undo() : baseline.slice();
            status("已撤销本次预览");
        }
    } catch(err) { if (s) lost(s,err.message); }
    finally { locked=false; sync(); }
}
el("ram").onclick=()=>finish("ram");
el("save").onclick=()=>finish("flash");
el("undo").onclick=()=>finish("undo");
navigator.hid?.addEventListener("disconnect",({device})=>{
    if (session && device===session.device) lost(session,"键盘已断开");
});
if (!navigator.hid) status("此浏览器无法使用 WebHID。请用桌面 Chrome 或 Edge，通过 localhost 或 HTTPS 打开此页。");
sync();
