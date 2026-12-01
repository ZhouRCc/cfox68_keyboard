// 仅连接正常键盘的厂商配置集合；Boot Keyboard 和 DFU 使用各自原有接口。
export const filter = { vendorId: 0x09d8, productId: 0x572a, usagePage: 0xff68, usage: 1 };
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
const info = 1, read = 2, begin = 3, write = 4, apply = 5, save = 6, defaults = 7;

export class KeymapSession {
    constructor(device) {
        this.device = device;
        this.sequence = 0;
    }

    async command(op, line = 0, token = 0, data) {
        const packet = new Uint8Array(40);
        packet[0] = op;
        packet[1] = this.sequence = (this.sequence + 1) & 255;
        packet[3] = line;
        new DataView(packet.buffer).setUint32(4, token, true);
        if (data) packet.set(data, 8);
        await this.device.sendFeatureReport(0, packet);
        const deadline = Date.now() + 8000;
        // Flash 任务完成后才回复成功，轮询期间不会重复提交写入命令。
        do {
            let view = await this.device.receiveFeatureReport(0);
            // 部分 HID 返回值在 40 字节配置报告前保留了编号 0。
            if (view.byteLength === 41 && view.getUint8(0) === 0)
                view = new DataView(view.buffer, view.byteOffset + 1, 40);
            const reply = new Uint8Array(view.buffer, view.byteOffset, view.byteLength);
            if (reply.length !== 40) throw new Error(`配置报告长度不匹配（收到 ${reply.length} 字节，预期 40 字节）`);
            if (reply[0] === op && reply[1] === packet[1] && reply[3] === line &&
                view.getUint32(4, true) === token && reply[2] !== 1) {
                if (reply[2] !== 0)
                    throw new Error(({2:"键值或编辑会话无效",3:"两层键位尚未传输完整",4:"Flash 保存失败",5:"灯效会话已改变，请重新连接并读取键盘"})[reply[2]] || "未知配置错误");
                return reply.slice(8);
            }
            await delay(15);
        } while (Date.now() < deadline);
        throw new Error("等待键盘配置应答超时，请重新连接键盘");
    }

    async open() {
        await this.device.open();
        try {
            const data = await this.command(info);
            this.lightingVersion = data[8];
            if (!data.slice(0, 8).every((v, i) => v === [67,70,54,56,1,2,5,15][i]))
                throw new Error("设备型号、布局或协议版本不匹配");
            return data;
        } catch (err) {
            await this.device.close().catch(() => {});
            throw err;
        }
    }

    async readLayer(layer, factory = false) {
        const rows = [];
        for (let row = 0; row < 5; ++row)
            rows.push((await this.command(factory ? defaults : read, layer*5 + row)).slice(0, 30));
        return rows;
    }

    async writeLayer(layer, rows, token) {
        for (let row = 0; row < 5; ++row)
            await this.command(write, layer*5 + row, token, rows[row]);
    }

    async submit(layers, persist) {
        const token = crypto.getRandomValues(new Uint32Array(1))[0] || 1;
        await this.command(begin, 0, token);
        for (let layer = 0; layer < 2; ++layer)
            await this.writeLayer(layer, layers[layer], token);
        await this.command(persist ? save : apply, 0, token);
    }
}
