import assert from "node:assert/strict";
import test from "node:test";
import { KeymapSession } from "../keymap.mjs";

class ConfigDevice {
    log = [];
    failSave = false;
    async open() {}
    async close() {}
    async sendFeatureReport(id, data) {
        assert.equal(id, 0);
        assert.equal(data.length, 40);
        this.packet = data.slice();
        this.log.push(this.packet);
        this.busy = this.packet[0] === 6;
    }
    async receiveFeatureReport(id) {
        assert.equal(id, 0);
        const reply = this.packet.slice();
        if (reply[0] === 1) reply.set([67,70,54,56,1,2,5,15],8);
        if (reply[0] === 2 || reply[0] === 7) reply[8] = reply[3] + 4;
        if (this.busy) { reply[2] = 1; this.busy = false; }
        else if (reply[0] === 6 && this.failSave) reply[2] = 4;
        return new DataView(reply.buffer);
    }
}

test("读取带零号前缀的 Windows 配置报告，保留事务字段的正确偏移",async()=>{
    const device = new ConfigDevice();
    const read = device.receiveFeatureReport.bind(device);
    device.receiveFeatureReport = async id => {
        const view = await read(id);
        const buffer = new Uint8Array(44);
        buffer.set(new Uint8Array(view.buffer),4);
        return new DataView(buffer.buffer,3,41);
    };
    const session = new KeymapSession(device);
    await session.open();
    assert.equal((await session.command(2,4,0x12345678))[0],8);
});

test("两层完整提交，组合键和事务编号随行传输", async () => {
    const device = new ConfigDevice(), session = new KeymapSession(device);
    await session.open();
    const layers = [await session.readLayer(0), await session.readLayer(1)];
    assert.equal(layers[1][4][0],13);
    layers[0][1].set([0x17,0x05],2);
    await session.submit(layers,true);
    const edit = device.log.slice(-12);
    assert.deepEqual(edit.map(p=>p[0]),[3,...Array(10).fill(4),6]);
    assert.deepEqual(edit.slice(1,11).map(p=>p[3]),[0,1,2,3,4,5,6,7,8,9]);
    assert.deepEqual(Array.from(edit[2].slice(10,12)),[0x17,0x05]);
    for (const p of edit) assert.deepEqual(p.slice(4,8),edit[0].slice(4,8));
    assert.notEqual(new DataView(edit[0].buffer).getUint32(4,true),0);
    await session.submit(layers,false);
    assert.equal(device.log.at(-1)[0],5);
});

test("Flash 写入失败时网页不能报告已保存", async () => {
    const device = new ConfigDevice(), session = new KeymapSession(device);
    await session.open();
    device.failSave = true;
    const layers = [await session.readLayer(0,true), await session.readLayer(1,true)];
    await assert.rejects(session.submit(layers,true),/Flash 保存失败/);
});
