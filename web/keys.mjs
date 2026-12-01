import { filter, KeymapSession } from "./keymap.mjs";

const el = id => document.getElementById(id);
const caps = [
    ["Esc","1","2","3","4","5","6","7","8","9","0","-","=","Backspace","~"],
    ["Tab","Q","W","E","R","T","Y","U","I","O","P","[","]","\\","Del"],
    ["Caps","A","S","D","F","G","H","J","K","L",";","'","Enter",null,"Ins"],
    ["Shift","Z","X","C","V","B","N","M",",",".","/","Shift",null,"↑","终端"],
    ["Ctrl","Win","Alt",null,null,"Space",null,null,null,"Fn","复制","粘贴","←","↓","→"]
];
const names = new Map([[0,"禁用"]]);
function add(first, labels) { labels.forEach((name, i) => names.set(first+i, name)); }
add(4, Array.from("ABCDEFGHIJKLMNOPQRSTUVWXYZ"));
add(30, Array.from("1234567890"));
add(40, ["Enter","Esc","Backspace","Tab","Space","-","=","[","]","\\","非美式 #",";","'","反引号",",",".","/","Caps Lock"]);
add(58, Array.from({length:12}, (_,i) => "F" + (i+1)));
add(70, ["Print Screen","Scroll Lock","Pause","Insert","Home","Page Up","Delete","End","Page Down","→","←","↓","↑","Num Lock","小键盘 /","小键盘 *","小键盘 -","小键盘 +","小键盘 Enter",...Array.from("1234567890", n=>"小键盘 "+n),"小键盘 .","非美式反斜杠","菜单"]);
const modifiers = ["左 Ctrl","左 Shift","左 Alt","左 Win","右 Ctrl","右 Shift","右 Alt","右 Win"];
add(0x70, modifiers);
add(0xe0, ["灯光开关","切换灯效","切换颜色","选择灯组"]);
add(0xf5, ["进入 DFU（长按）","降低亮度","提高亮度","静音","降低音量","提高音量","重启键盘","粘贴","终端","复制","Fn"]);
for (const [code,name] of names) el("code").add(new Option(name, code));
const boxes = modifiers.map((name, i) => {
    const box = document.createElement("input"), label = document.createElement("label");
    box.type = "checkbox";
    box.value = 1 << i;
    label.append(box, name);
    el("mods").append(label);
    return box;
});
let session, layers, layer = 0, row = 0, col = 0, busy = false;
const buttons = [];
function labelFor(code, mods) {
    return [...modifiers.filter((_,i) => mods & (1 << i)), names.get(code) || "键值 "+code].join(" + ");
}
for (const [r, capsRow] of caps.entries()) {
    const line = document.createElement("div");
    line.className = "keyrow";
    buttons[r] = [];
    capsRow.forEach((cap,c) => {
        if (!cap) return;
        const button = document.createElement("button");
        const legend = document.createElement("small"), value = document.createElement("b");
        legend.textContent = cap;
        button.append(legend,value);
        button.className = "keycap";
        if (cap === "Space") button.classList.add("space");
        else if (["Shift","Enter","Backspace","Caps","Tab"].includes(cap)) button.classList.add("wide");
        button.onclick = () => { row = r; col = c; render(); };
        buttons[r][c] = button;
        line.append(button);
    });
    el("board").append(line);
}
function refresh() {
    el("connect").disabled = busy || !navigator.hid || !!session;
    el("editor").disabled = busy || !session || !layers;
}
function render() {
    refresh();
    for (const [r, line] of buttons.entries()) line.forEach((button,c) => {
        const value = layers?.[layer][r];
        const name = value ? labelFor(value[2*c], value[2*c+1]) : "—";
        button.lastChild.textContent = name;
        button.title = caps[r][c] + " → " + name;
        button.setAttribute("aria-pressed", r === row && c === col);
    });
    if (!layers) return;
    const data = layers[layer][row], code = data[col*2], mods = data[col*2+1];
    el("selection").textContent = (layer ? "Fn 层" : "基础层") + " · " + caps[row][col];
    el("code").value = code;
    el("mods").disabled = code < 4 || code > 0x65;
    boxes.forEach((box,i) => box.checked = !!(mods & (1 << i)));
    el("preview").textContent = "按下输出　" + labelFor(code,mods);
}
function edit() {
    const data = layers[layer][row], code = Number(el("code").value);
    data[2*col] = code;
    data[2*col+1] = code >= 4 && code <= 0x65 ? boxes.reduce((v,b) => v | (b.checked ? Number(b.value) : 0), 0) : 0;
    el("state").textContent = "有未提交的键位修改";
    render();
}
el("code").onchange = edit;
boxes.forEach(box => box.onchange = edit);
el("layer").onchange = () => { layer = Number(el("layer").value); render(); };

async function run(job) {
    if (busy) return;
    busy = true;
    refresh();
    try { await job(); }
    catch (error) { el("state").textContent = error.message; }
    finally { busy = false; render(); }
}
async function readBoth(s, factory) {
    const first = await s.readLayer(0, factory);
    return [first, await s.readLayer(1, factory)];
}
el("connect").onclick = () => run(async () => {
    const [device] = await navigator.hid.requestDevice({filters:[filter]});
    if (!device) throw new Error("未选择设备。请确认已升级应用固件，并在正常键盘模式下连接。");
    const s = new KeymapSession(device);
    await s.open();
    try { layers = await readBoth(s, false); }
    catch (error) { await device.close().catch(()=>{}); throw error; }
    session = s;
    el("state").textContent = "已读取键盘当前使用的两层键位";
});
el("factory").onclick = () => run(async () => {
    layers = await readBoth(session, true);
    el("state").textContent = "已载入出厂键位，点击应用或保存后生效";
});
function submit(save) {
    return run(async () => {
        el("state").textContent = save ? "正在保存并校验…" : "正在应用…";
        await session.submit(layers, save);
        el("state").textContent = save ? "已保存到键盘，断电后保留" : "已在 RAM 中生效，重启后恢复已保存的键位";
    });
}
el("apply").onclick = () => submit(false);
el("save").onclick = () => submit(true);
navigator.hid?.addEventListener("disconnect", ({device}) => {
    if (device !== session?.device) return;
    session = layers = undefined;
    el("state").textContent = "键盘已断开，请重新连接";
    render();
});
if (!navigator.hid) el("state").textContent = "请用支持 WebHID 的桌面 Chrome 或 Edge，通过 localhost 或 HTTPS 打开。";
render();
