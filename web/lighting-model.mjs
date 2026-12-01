import { KeymapSession } from "./keymap.mjs?rev=ram-2";

export const size = 224;
export const groupOffset = group => group * 5;
const maskOffset = 10, colorsOffset = 19;
export function defaultLights() {
    const a = new Uint8Array(size);
    for (const offset of [0,5]) a.set([1,1,255,0,255], offset);
    return a;
}
export function groupColor(a, group) { return a.slice(groupOffset(group)+2, groupOffset(group)+5); }
export function overridden(a, key) { return !!(a[maskOffset+(key>>3)] & (1 << (key%8))); }
export function keyColor(a, key) {
    const i = colorsOffset+key*3;
    return overridden(a,key) ? a.slice(i,i+3) : groupColor(a,0);
}
export function setKey(a, key, rgb) {
    const byte = maskOffset+(key>>3), bit = 1 << (key%8);
    if (rgb) a[byte] |= bit;
    else a[byte] &= ~bit;
    a.set(rgb || [0,0,0], colorsOffset+key*3);
}
export function hex(rgb) {
    return "#" + Array.from(rgb, n=>n.toString(16).padStart(2,"0")).join("").toUpperCase();
}
export function toRgb(h, s, v) {
    const component = n => {
        const k = (n+h/60)%6;
        return Math.round(255*v*(1-s*Math.max(0,Math.min(k,4-k,1))));
    };
    return [component(5),component(3),component(1)];
}
export function toHsv([r,g,b], oldHue=0) {
    const max = Math.max(r,g,b), d = max-Math.min(r,g,b);
    let h = oldHue;
    if (d) {
        if (max===r) h=(g-b)/d;
        else if (max===g) h=2+(b-r)/d;
        else h=4+(r-g)/d;
        h=(h*60+360)%360;
    }
    return [h, max ? d/max : 0, max/255];
}

export class LightingSession extends KeymapSession {
    async start() {
        const info = await this.open();
        if (!info || info.length < 9) throw new Error("未读到完整设备信息，请刷新灯效页面并重新连接。");
        this.lightingVersion = info[8];
        if (this.lightingVersion !== 2) throw new Error(`已识别 cfox68，灯效协议 v${this.lightingVersion}。本页需要支持亮度上限的 v2 应用固件。`);
        this.token = crypto.getRandomValues(new Uint32Array(1))[0] || 1;
        await this.command(16,0,this.token);
        const snapshot = new Uint8Array(size);
        for (let page=0; page<size/32; ++page)
            snapshot.set(await this.command(17,page,this.token),page*32);
        this.sent = snapshot.slice();
        this.baseline = snapshot.slice();
        return snapshot;
    }

    // 调用方串行发送。拖动时只传变化的页，最后一个命令统一切换整帧配置。
    async publish(snapshot, action="preview") {
        let changed = false;
        for (let offset=0; offset<size; offset+=32) {
            const block = snapshot.subarray(offset,offset+32);
            if (block.every((v,i)=>v===this.sent[offset+i])) continue;
            await this.command(18,offset/32,this.token,block);
            changed = true;
        }
        // 手动应用到 RAM 时，即使自动预览刚发过相同数据，也要等键盘确认。
        if (changed || action!=="preview") await this.command(action==="flash" ? 20 : 19,0,this.token);
        this.sent = snapshot.slice();
        if (action==="flash") this.baseline = snapshot.slice();
    }

    async undo() {
        await this.command(21,0,this.token);
        this.sent = this.baseline.slice();
        return this.sent.slice();
    }
}
