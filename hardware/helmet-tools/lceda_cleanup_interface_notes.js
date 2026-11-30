// 临时清理脚本：删除本轮生成的“接口说明”文本和矩形框。
// 不删除元件、导线、网络标签或页框。
;(async () => {
  const texts = await eda.sch_PrimitiveText.getAll();
  if (texts.length) await eda.sch_PrimitiveText.delete(texts);

  const rects = await eda.sch_PrimitiveRectangle.getAll();
  if (rects.length) await eda.sch_PrimitiveRectangle.delete(rects);

  eda.sys_Message.show('已清理接口说明框：文本 ' + texts.length + ' 个，矩形 ' + rects.length + ' 个。');
})();
