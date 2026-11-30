# 素材、模型与 AI 辅助记录

记录日期：2026-10-02；版本 `team-primary-final-closeout-software-20261002`。本表是来源线索与待确认项，不是授权/比赛合规结论。本轮未下载新数据、重训模型或生成比赛录像。

## 1. 演示识别图片

本轮核对 `web-admin/src/assets/demo-detection/` 三张图片与本地 `../救援头盔/协同指挥平台/edge-impulse-dataset/upload/` 同类图片 SHA256 一致：

| 网页文件 | 本地训练资料文件 | SHA256 |
| --- | --- | --- |
| person-0000.jpg | person/person_0000.jpg | 87B41C518E4B373A840C82BF1FA2517E4B70AF850C17F47E659895C51468EC07 |
| cat-0000.jpg | cat/cat_0000.jpg | 0890FE629531ABF9177BF663B52DB56893716203D7EDF4F61EF3239911A93480 |
| dog-0000.jpg | dog/dog_0000.jpg | 0ABE9DE2F56261A3EC3BC123B3234E68CAD18CADB396DF37D2998061CF27C1FD |

`prepare_dataset.py` 的来源线索为 Microsoft Dogs vs Cats（猫狗）、Hugging Face Hamdy20002/COCO_Person（人）、Wikimedia Commons（背景），预处理尺寸 320×240。来源注释不证明每张图片授权或可公开参赛；团队仍需核对原始页面、许可、作者/署名、个人肖像及使用范围，保留实际依据。

网页显示的是静态训练资料截图与内存演示记录，不是实机直播，也不是本轮模型推理。其演示分数不能作为训练或实测准确率。

## 2. 模型实现与需核对问题

本地 `train_local.py` 配置：Keras MobileNetV2、alpha=0.35、ImageNet 骨干冻结、96×96 输入、person/cat/dog/background 四分类头及量化导出；同目录存在 `model/model_int8.tflite`、`labels.txt`、C 数组。本轮只审查文件，不证明当前相机实际运行的二进制与它一致。

**发现的类别顺序风险**：当前训练/评估调用 `image_dataset_from_directory` 未显式传 `class_names`。本机 Keras 源码文档说明默认按字母顺序；目录为 background/cat/dog/person，而 `CLASSES`/labels.txt/评估名字写 person/cat/dog/background。可能导致 person/background 的输出解释互换，即使索引准确率仍显示正常。没有本轮逐类推理、原始训练日志和相机模型哈希，不能断言已部署模型一定如此，也不能忽略此风险。下一次模型验收必须核对真实 class_names、导出标签、固件索引和逐类已知样本；本轮没有直接改标签、替换模型或重训，以免在未验证情况下改变设备识别。

训练脚本设置不是实际成绩。提交前需补实际数据划分/去重、独立测试集、每类混淆矩阵、量化前后指标、版本/模型哈希、板端耗时/内存及失败样例；缺失就不写“准确率提高”“可靠识别受困人员”等无依据结论。四分类不自动等于目标检测/定位框，也不自动证明野外救援泛化。

## 3. 代码、第三方与原创贡献

队友网页/App 为主版基线；本轮针对现有工程做状态同步、权限/反馈、请求回执、资源生命周期、布局和交付记录。不能把第三方底层引擎写成团队原创：Vue/Vite、Spring Boot/JPA、MQTT 客户端、LiveKit、高德服务、Arduino/ESP32、LVGL、Keras/MobileNetV2/TFLite 等依赖应按真实清单及许可署名。

原创贡献候选需由团队确认实际作者：事件闭环业务、人员装备绑定、权限约束、任务回执与定位协同、识别配置贯通、交互与嵌入式适配。不得据此声称自研 GIS 引擎、基础模型、OTA 或完整离线补传。

## 4. AI 使用披露草稿

本轮使用 Codex 辅助代码审查、局部实现、自动测试、布局检查与说明文档；演示业务记录为隔离模拟数据。AI 没有代替实机测量、训练实验或作者确认。原有助手图像/背景的工具、时间和作者来源需团队从实际生成记录补齐，不能猜测。

团队提交前补充：成员姓名/负责范围、队友与本人版本关系、实际使用的 AI 工具与版本/日期、生成/修改范围、人工复核责任、第三方许可证据、学校截止与类别要求。当前字段未提供，所以未填虚构作者或合规承诺。
