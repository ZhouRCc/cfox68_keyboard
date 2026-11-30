import assert from "node:assert/strict";
import test from "node:test";
import { connectDfu, usbFilter, validateImage } from "../dfu.mjs";

const start = 0x08008000;
const flashMap = "@Internal Flash /0x08008000/02*016Kg,01*064Kg";
function firmware(length) {
    const bytes = Uint8Array.from({ length }, (_, i) => i % 251);
    const view = new DataView(bytes.buffer);
    view.setUint32(0, 0x2001fff8, true);
    view.setUint32(4, start + 9, true);
    return bytes;
}

// 按设备端允许的 DFU 状态接收请求。只有擦写后的 GETSTATUS 才能推进下载。
class FakeBootloader {
    constructor() {
        Object.assign(this, usbFilter);
        this.productName = "cfox68 USB DFU";
        this.alt = { alternateSetting: 0, interfaceClass: 0xfe, interfaceSubclass: 1,
            interfaceProtocol: 2, interfaceName: flashMap };
        this.state = 2;
        this.erased = [];
        this.flash = new Uint8Array(96 * 1024);
        this.written = 0;
        this.commits = 0;
    }
    async open() {}
    async close() { this.closed = true; }
    async selectConfiguration(n) {
        assert.equal(n, 1);
        this.configuration = { configurationValue: n, interfaces: [{ interfaceNumber: 0, alternate: this.alt }] };
    }
    async claimInterface(n) { assert.equal(n, 0); }
    async controlTransferOut({ request, value, index }, data) {
        assert.equal(index, 0);
        if (request === 1) {
            assert.ok([2, 5].includes(this.state));
            if (!data.length) {
                this.commits++;
                this.state = 6;
            } else {
                this.state = 3;
                if (value === 0) {
                    const addr = new DataView(data.buffer, data.byteOffset).getUint32(1, true);
                    if (data[0] === 0x41) this.erased.push(addr);
                    else { assert.equal(data[0], 0x21); this.base = addr; }
                } else {
                    assert.equal(this.base, start);
                    assert.equal((value - 2) * 1024, this.written);
                    assert.ok(data.length <= 1024);
                    this.flash.set(data, this.written);
                    this.written += data.length;
                }
            }
        } else if (request === 6) {
            assert.ok([2, 5, 9].includes(this.state));
            this.state = 2;
        } else {
            assert.equal(request, 4);
            assert.equal(this.state, 10);
            this.state = 2;
        }
        return { status: "ok", bytesWritten: data.length };
    }
    async controlTransferIn({ request, value }, length) {
        let reply;
        if (request === 3) {
            if (this.state === 6 && this.lost) throw new Error("设备断开");
            if (this.state === 3) this.state = 4;
            reply = Uint8Array.of(this.state === 10 ? 3 : 0, 0, 0, 0, this.state, 0);
            if (this.state === 4) this.state = 5;
            if (this.state === 6) this.state = 7;
        } else {
            assert.equal(request, 2);
            assert.ok([2, 9].includes(this.state));
            this.state = 9;
            reply = this.flash.slice((value - 2) * 1024, (value - 2) * 1024 + length);
            if (this.corrupt) reply[0] ^= 1;
            if (this.short) reply = reply.slice(1);
        }
        return { status: "ok", data: new DataView(reply.buffer) };
    }
}

for (const [length, addresses] of [
    [1024, [start]], [16384, [start]], [16385, [start, 0x0800c000]],
    [96 * 1024, [start, 0x0800c000, 0x08010000]]
]) {
    test("写入并回读 " + length + " 字节", async () => {
        const device = new FakeBootloader();
        device.state = 10; // 上次失败后允许重来
        const session = await connectDfu(device);
        const bytes = firmware(length);
        await session.upgrade(bytes, () => {});
        assert.deepEqual(device.erased, addresses);
        assert.equal(device.written, bytes.length);
        assert.equal(device.commits, 1);
        assert.equal(device.state, 7);
    });
}

test("拒绝 Bootloader BIN、截断、错误栈顶和越界文件", () => {
    for (const [offset, word] of [[4, 0x08000101], [4, start + 33], [4, start + 8], [0, 0x20020000]]) {
        const bytes = firmware(32);
        new DataView(bytes.buffer).setUint32(offset, word, true);
        assert.throws(() => validateImage(bytes));
    }
    for (const size of [0, 8, 96 * 1024 + 1]) assert.throws(() => validateImage(new Uint8Array(size)));
});

test("拒绝同 VID/PID 的其他设备或分区", async () => {
    for (const field of ["productName", "interfaceName", "interfaceProtocol"]) {
        const device = new FakeBootloader();
        (field === "productName" ? device : device.alt)[field] = "other";
        await assert.rejects(connectDfu(device));
        assert.deepEqual(device.erased, []);
    }
});

test("文件无效时不擦除", async () => {
    const device = new FakeBootloader();
    const session = await connectDfu(device);
    await assert.rejects(session.upgrade(new Uint8Array(32), () => {}));
    assert.deepEqual(device.erased, []);
});

test("连接时只读查询 DFU 状态，设备无应答时关闭连接", async () => {
    const device = new FakeBootloader();
    device.controlTransferIn = async (setup, length) => {
        assert.deepEqual(setup, { requestType: "class", recipient: "interface", index: 0, request: 3, value: 0 });
        assert.equal(length, 6);
        return { status: "stall" };
    };
    await assert.rejects(connectDfu(device), /USB 读取失败/);
    assert.equal(device.closed, true);
    assert.deepEqual(device.erased, []);
});

for (const fault of ["corrupt", "short", "lost"]) {
    test("升级失败可见：" + fault, async () => {
        const device = new FakeBootloader();
        device[fault] = true;
        const session = await connectDfu(device);
        await assert.rejects(session.upgrade(firmware(1300), () => {}),
            fault === "lost" ? /断开/ : fault === "short" ? /不完整/ : /校验失败/);
        assert.equal(device.commits, fault === "lost" ? 1 : 0);
    });
}
