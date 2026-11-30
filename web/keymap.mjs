// 后续在键盘正常模式下提供此接口，键位坐标与固件 keymaps[layer][row][col] 一致。
// readLayer(layer) 返回按行排列的 5 × 15 个键值，writeLayer(layer, keys) 写入同一格式。
// 当前固件只有键盘和媒体报告，界面可以通过 supported 判断是否显示改键入口。
export const keymap = {
    supported: false,
    async readLayer(layer) {
        throw new Error("当前固件尚未提供读取键位的接口。");
    },
    async writeLayer(layer, keys) {
        throw new Error("当前固件尚未提供写入键位的接口。");
    }
};
