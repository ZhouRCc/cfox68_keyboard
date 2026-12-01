import test from "node:test";
import assert from "node:assert/strict";
import { defaultLights, groupColor, keyColor, setKey, overridden, hex, toHsv, toRgb, LightingSession } from "../lighting-model.mjs";

test("旧固件缺少硬件输出限幅时，连接不下发调色命令",async()=>{
    const session = new LightingSession({});
    session.open = async()=>Uint8Array.of(67,70,54,56,1,2,5,15,1);
    session.command = async()=>assert.fail("不应开启编辑会话");
    await assert.rejects(session.start(),/亮度上限/);
});

test("全部灯组调色保留独立色，包括黑色覆盖和最后一个轴",()=>{
    const config=defaultLights();
    for (const i of [0,67]) setKey(config,i,[0,0,0]);
    for (const offset of [2,7]) config.set([12,34,56],offset);
    assert.equal(hex(groupColor(config,1)),"#0C2238");
    assert.equal(hex(keyColor(config,2)),"#0C2238");
    assert.equal(hex(keyColor(config,67)),"#000000");
    setKey(config,67,null);
    assert.ok(!overridden(config,67) && overridden(config,0));
    assert.equal(hex(keyColor(config,67)),"#0C2238");
});

test("HSV 和 RGB 同步，纯黑、灰色、低亮度保留精度",()=>{
    for (const r of [0,1,16,127,255]) for (const g of [0,1,16,127,255]) for (const b of [0,1,16,127,255])
        assert.deepEqual(toRgb(...toHsv([r,g,b])),[r,g,b]);
    assert.equal(toHsv([5,5,5],211)[0],211);
});

test("局部预览只发变化的页，保存要等固件确认",async()=>{
    const session=new LightingSession({});
    session.token=7;
    session.sent=defaultLights();
    const draft=session.sent.slice(), ops=[];
    session.command=async(op,p,token)=>{ assert.equal(token,7); ops.push([op,p]); };
    setKey(draft,67,[0xab,0xcd,0xef]);
    await session.publish(draft);
    assert.deepEqual(ops,[[18,0],[18,6],[19,0]]);
    await session.publish(draft,"ram");
    assert.deepEqual(ops,[[18,0],[18,6],[19,0],[19,0]]);
    await session.publish(draft,"flash");
    assert.equal(ops.at(-1)[0],20);
    const trial=draft.slice();
    setKey(trial,1,[0,0,0]);
    await session.publish(trial);
    assert.deepEqual(await session.undo(),draft);
    session.command=async()=>{ throw new Error("Flash 保存失败"); };
    await assert.rejects(session.publish(trial,"ram"));
    await assert.rejects(session.publish(trial,"flash"));
    assert.deepEqual(session.baseline,draft);
});
