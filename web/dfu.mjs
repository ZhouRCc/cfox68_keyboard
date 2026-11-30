// 与 Bootloader/usb_dfu_device.c 和链接脚本对应。扇区 5 保存灯效配置。
export const usbFilter = { vendorId: 0x0483, productId: 0xdf11 };
const product = "cfox68 USB DFU";
const flashMap = "@Internal Flash /0x08008000/02*016Kg,01*064Kg";
const start = 0x08008000;
const end = 0x08020000;
const stackTop = 0x2001fff8;
const sectors = [start, 0x0800c000, 0x08010000];
const blockSize = 1024;
const request = { download: 1, upload: 2, status: 3, clear: 4, abort: 6 };
const state = { idle: 2, sync: 3, busy: 4, downloaded: 5, finishing: 6, finished: 7, uploaded: 9, error: 10 };
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

export function validateImage(bytes) {
    if (bytes.byteLength < 10 || bytes.byteLength > end - start)
        throw new Error("文件大小不符合 cfox68 应用分区要求（最多 96 KiB）。");
    const vector = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const reset = vector.getUint32(4, true);
    const entry = reset - 1;
    if (vector.getUint32(0, true) !== stackTop || !(reset & 1) ||
        entry < start + 8 || entry + 2 > start + bytes.length)
        throw new Error("启动向量不匹配。请选择为 0x08008000 链接的 cfox68 应用 BIN。");
}

async function interfaceName(device, alternate) {
    if (alternate.interfaceName) return alternate.interfaceName;
    // 部分系统只提供接口编号，直接读取本 Bootloader 的接口字符串（索引 5）。
    const { status, data } = await device.controlTransferIn({
        requestType: "standard", recipient: "device", request: 6, value: 0x0305, index: 0x0409
    }, 255);
    if (status !== "ok" || !data || data.byteLength < 2 ||
        data.getUint8(1) !== 3 || data.getUint8(0) !== data.byteLength) return "";
    return new TextDecoder("utf-16le").decode(new Uint8Array(data.buffer, data.byteOffset + 2, data.byteLength - 2));
}

export async function connectDfu(device) {
    // STM32 ROM 也使用同一组 VID/PID，确认产品和应用分区后才允许写入。
    if (device.vendorId !== usbFilter.vendorId || device.productId !== usbFilter.productId ||
        device.productName !== product)
        throw new Error("此设备不是 cfox68 USB DFU，请确认键盘已安装项目的 Bootloader。");
    await device.open();
    try {
        if (device.configuration?.configurationValue !== 1) await device.selectConfiguration(1);
        const iface = device.configuration.interfaces.find(item => item.interfaceNumber === 0);
        const alt = iface?.alternate;
        if (!alt || alt.alternateSetting !== 0 || alt.interfaceClass !== 0xfe ||
            alt.interfaceSubclass !== 1 || alt.interfaceProtocol !== 2 ||
            await interfaceName(device, alt) !== flashMap)
            throw new Error("DFU 接口或应用分区不匹配，请检查键盘型号。");
        await device.claimInterface(0);
        const session = new DfuSession(device);
        // 用只读 GETSTATUS 确认网页能与 Bootloader 通信，连接成功时即可显示 DFU 状态。
        await session.status();
        return session;
    } catch (error) {
        await device.close().catch(() => {});
        throw error;
    }
}

class DfuSession {
    constructor(device) {
        this.device = device;
    }

    setup(code, value) {
        return { requestType: "class", recipient: "interface", index: 0, request: code, value };
    }

    async read(code, value, length) {
        const { status, data } = await this.device.controlTransferIn(this.setup(code, value), length);
        if (status !== "ok" || data?.byteLength !== length) throw new Error("USB 读取失败或数据不完整。");
        return new Uint8Array(data.buffer, data.byteOffset, length);
    }

    async send(code, value = 0, bytes = new Uint8Array()) {
        const result = await this.device.controlTransferOut(this.setup(code, value), bytes);
        if (result.status !== "ok" || result.bytesWritten !== bytes.length)
            throw new Error("USB 发送失败或数据不完整。");
    }

    async status() {
        const data = await this.read(request.status, 0, 6);
        return { error: data[0], delay: data[1] + 256 * data[2] + 65536 * data[3], state: data[4] };
    }

    async waitFor(expected, pending) {
        const deadline = Date.now() + 15000;
        for (;;) {
            const result = await this.status();
            if (result.error) throw new Error("Bootloader 返回 DFU 错误码 " + result.error + "。");
            if (result.state === expected) return;
            if (!pending.includes(result.state)) throw new Error("意外的 DFU 状态 " + result.state + "。");
            const delay = Math.max(1, result.delay);
            if (Date.now() + delay > deadline) throw new Error("等待 Bootloader 应答超时。");
            await sleep(delay);
        }
    }

    async download(block, bytes) {
        await this.send(request.download, block, bytes);
        // 第一次 GETSTATUS 触发真正的擦写，然后按设备给出的间隔查询。
        await this.waitFor(state.downloaded, [state.sync, state.busy]);
    }

    async command(code, address) {
        const bytes = new Uint8Array(5);
        bytes[0] = code;
        new DataView(bytes.buffer).setUint32(1, address, true);
        await this.download(0, bytes);
    }

    async upgrade(bytes, progress) {
        validateImage(bytes);
        const current = await this.status();
        if (current.state === state.error) await this.send(request.clear);
        else if ([state.downloaded, state.uploaded].includes(current.state)) await this.send(request.abort);
        await this.waitFor(state.idle, []);

        const used = sectors.filter(address => address < start + bytes.length);
        progress("擦除应用扇区", 0, used.length);
        for (const [i, address] of used.entries()) {
            await this.command(0x41, address);
            progress("擦除应用扇区", i + 1, used.length);
        }
        await this.command(0x21, start);
        progress("写入固件", 0, bytes.length);
        for (let offset = 0; offset < bytes.length; offset += blockSize) {
            const block = bytes.subarray(offset, offset + blockSize);
            await this.download(2 + offset / blockSize, block);
            progress("写入固件", offset + block.length, bytes.length);
        }

        // ABORT 只结束当前传输，使设备允许回读。回读一致后才提交启动向量。
        await this.send(request.abort);
        progress("回读校验", 0, bytes.length);
        for (let offset = 0; offset < bytes.length; offset += blockSize) {
            const length = Math.min(blockSize, bytes.length - offset);
            const block = await this.read(request.upload, 2 + offset / blockSize, length);
            const wrong = block.findIndex((value, i) => value !== bytes[offset + i]);
            if (wrong !== -1) throw new Error("回读校验失败，地址 0x" + (start + offset + wrong).toString(16) + "。");
            progress("回读校验", offset + length, bytes.length);
        }
        await this.send(request.abort);
        progress("提交并重启", 0, 1);
        await this.send(request.download);
        await this.waitFor(state.finished, [state.finishing]);
        progress("提交并重启", 1, 1);
    }
}
