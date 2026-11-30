import { connectDfu, usbFilter, validateImage } from "./dfu.mjs";

const el = id => document.getElementById(id);
const usb = navigator.usb;
let session, image;
let busy = false;

function status(message, error = false) {
    el("status").textContent = message;
    el("status").classList.toggle("error", error);
}

function log(message) {
    el("log").append(document.createTextNode(new Date().toLocaleTimeString() + "  " + message + "\n"));
    el("save").disabled = false;
}

function refresh() {
    el("connect").disabled = !usb || busy || !!session;
    el("file").disabled = busy;
    el("write").disabled = busy || !session || !image;
    el("device").textContent = session ? session.device.productName : "等待连接";
}

el("connect").onclick = async () => {
    busy = true;
    refresh();
    try {
        const device = await usb.requestDevice({ filters: [usbFilter] });
        session = await connectDfu(device);
        log(device.productName + " 已响应 DFU 状态查询。");
        status(image ? "已确认 DFU 模式，可以开始写入。" : "已确认 DFU 模式，请选择应用 BIN 文件。");
    } catch (error) {
        const message = error.name === "NotFoundError" ? "未选择设备。如果列表为空，请长按 Fn+U 两秒；Windows 还需为 cfox68 USB DFU 加载 WinUSB 驱动。" :
            "连接失败：" + error.message + " Windows 下请检查 DFU 设备是否使用 WinUSB 驱动。";
        status(message, true);
        log(message);
    } finally {
        busy = false;
        refresh();
    }
};

el("file").onchange = async event => {
    const file = event.target.files[0];
    image = undefined;
    el("filename").textContent = file?.name || "请选择应用 BIN 文件";
    if (!file) { refresh(); return; }
    busy = true;
    refresh();
    try {
        if (!/\.bin$/i.test(file.name) || file.size > 96 * 1024) throw new Error("请选择 96 KiB 以内的应用 BIN。");
        const bytes = new Uint8Array(await file.arrayBuffer());
        validateImage(bytes);
        image = bytes;
        el("filename").textContent = file.name + " · " + file.size.toLocaleString() + " 字节";
        log("已检查文件大小和启动向量：" + file.name);
        status(session ? "准备就绪，可以开始写入。" : "固件已就绪，请连接 DFU 设备。");
    } catch (error) {
        status(error.message, true);
        log(error.message);
    } finally {
        busy = false;
        refresh();
    }
};

el("write").onclick = async () => {
    if (busy || !session || !image) return;
    busy = true;
    refresh();
    const device = session.device;
    let phase;
    try {
        await session.upgrade(image, (name, done, total) => {
            if (name !== phase) {
                phase = name;
                log(name);
                status(name);
            }
            const percent = Math.floor(100 * done / total);
            el("progress").value = percent;
            el("percent").textContent = percent + "%";
        });
        status("升级完成。固件回读一致，键盘已确认提交并将重启。");
        log("收到 Bootloader 提交确认。");
    } catch (error) {
        const message = error.message + " 本页未确认升级完成。若键盘仍在 DFU 模式，请重连并从头写入。";
        status(message, true);
        log(message);
        el("details").open = true;
    } finally {
        await device.close().catch(() => {});  // 重启后 USB 设备可能已经离线
        session = undefined;
        busy = false;
        refresh();
    }
};

usb?.addEventListener("disconnect", event => {
    if (session?.device !== event.device) return;
    session = undefined;
    if (!busy) status("设备已断开。");
    refresh();
});

el("save").onclick = () => {
    const link = document.createElement("a");
    const url = URL.createObjectURL(new Blob([el("log").textContent], { type: "text/plain;charset=utf-8" }));
    link.href = url;
    link.download = "cfox68-dfu-" + Date.now() + ".log";
    link.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
};

if (!usb) status("此页面需要 WebUSB。请用桌面 Chrome 或 Edge 通过 localhost 或 HTTPS 打开。", true);
refresh();
