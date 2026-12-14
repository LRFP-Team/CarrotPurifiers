# 保卫萝卜净化器

这是一个面向《保卫萝卜 2》5.2.8 版本的 LSPosed 模块，用于跳过激励视频广告并直接领取对应奖励，同时优化道具数量显示。

考虑到宿主语言仅为中文，因此本文档仅提供中文表述。为简化表述，以下以“插件”代称“保卫萝卜净化器”。

插件的应用包名为 ``com.lrfp.carrots``，使用 libxposed API 102（兼容 API 101），未提供任何桌面启动入口、LSPosed 管理器启动入口或其它 Activity，
并在 ``module.prop`` 中声明仅含有 ``com.carrot.iceworld`` 的静态作用域。

> 声明：本存储库全程由 Gemini 4 Neon High (Orchestrator Model) 和 Gemini 4 Hydrogen Medium (Executor Model) 生成。
> 不得将本存储库及其任何衍生代码用于任何违法、侵权或破坏性活动，也不得用于商业用途。请在遵守当地法律法规及目标软件服务条款的前提下使用，使用者应自行承担因使用或分发本存储库产生的一切风险与责任。

## 动机

2026 年 6 月 17 日，《保卫萝卜 2》发布了更新。本以为这次更新会更新关卡，结果发现只更新了广告 SDK。
广告虽然是能稳定提供了，但不再像历史版本那样可以直接手动关闭广告领取奖励。
新植入的广告 SDK 要求用户完成以下令人作呕的行为中的一个后才给用户发放奖励，故让生成式人工智能写下此插件。

- 不停地跳转第三方应用，并要求用户在第三方应用停留十余秒，在第三方应用停留期间并不告知用户秒数。
- 下载大型安装包，即使安装完成，这些安装包也不会被自动清理，也没有提供清理入口，只能靠有一定技术背景的用户手动删除。
- 要求用户在应用内长时间地交互式浏览某一网页。

全部关卡通关后，若玩家每日坚持领取奖励道具并完成每日一战，道具数量通常可达三位数。此时若仅显示“99+”，玩家将难以在每日道具中出现三个道具时判断应选择哪一个。
鉴于宿主端“99+”占三个半角字符，拟设计为精确显示三位数；当数量达到或超过四位数时，统一显示“1k+”。

## 原理

针对 ``com.carrot.iceworld.AdHelper`` 进行 Hook 以跳过激励视频广告并直接领取对应奖励：

- 阻止广告聚合 SDK 初始化与预加载（``initWindmillSdk``、``loadRewardAd``、``createChannelAd``、``checkIsAdClosed``）。
- 始终向宿主逻辑返回广告可用（``checkAdVedio`` 返回 ``1``，``isRewardAdReady`` 与 ``isLeftPlatformATimes`` 返回 ``true``）。
- 拦截 ``showAdVedio(String)``，不拉起广告界面，而是经主线程调用 ``AdHelper.runNativeCallback()``，在 Cocos2d-x GL 线程安全触发 ``AdHelper.jniLandingPageClose()`` 发放奖励。

针对 ``libgame.so``（``arm64-v8a``）进行原生层 Hook 以优化道具数量显示：

- 在 ``CarrotFantasy.<clinit>`` 加载 ``libgame.so`` 后注入 ``libcarrots_native.so``，先严格校验指令与虚表指纹，避免不兼容版本误改内存。
- 将关卡内底部道具栏与道具界面/商店共计 17 处渲染与刷新逻辑中的 38 条阈值比较指令从 ``99`` / ``100`` 提升至 ``999`` / ``1000``，使 ``100~999`` 直接走原版数字贴图渲染具体数量。
- 对三位数标签的显示处理如下：
  - 通过 ``CCLabelAtlas::create`` 调用点，追踪上述 17 处道具数量标签。
  - 在 ``CCLabelAtlas`` 虚表（``setString``、``setScale``、``setPosition`` 及析构函数）上，对三位数应用紧凑缩放（``scaleX = 0.54``、``scaleY = 0.60``）。
  - 采用左下角锚点居中补偿，确保三位数清晰居中显示在圆形角标内。
- Hook ``CCSprite::createWithSpriteFrameName``，当数量达到 ``≥ 1000`` 触发加载原版 ``99+`` 切图 ``BarCounter03.png`` 时，按原角标尺寸动态创建带描边的 ``CCLabelTTF`` 显示 ``1k+``。

## 构建

在 Windows 上，在本存储库根目录下执行如下代码进行构建。

```powershell
.\gradlew.bat assembleRelease
```

在非安卓的类 Unix 系统上，在本存储库根目录下执行如下代码进行构建。

```shell
./gradlew
```

输出 APK 位于 ``app/build/outputs/apk/release/``。
