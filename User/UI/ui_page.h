/**
 * @file ui_page.h
 * 公共页面契约与注册对象声明。页面回调由 core 调用，禁止回调内重入管理器。
 * EN: Shared page contracts and descriptor declarations. core calls page hooks; callbacks must
 *     not reenter the manager.
 */

#ifndef UI_PAGE_H
#define UI_PAGE_H

#include <stdint.h>
#include "app_input.h"
#include "ui_draw.h"
#include "ui_model.h"
#include "com_status.h"

typedef enum
{
    UI_PAGE_HOME = 0,
    UI_PAGE_CONTROL,
    UI_PAGE_FAN,

    UI_PAGE_COUNT
} ui_page_id_t;

typedef enum
{
    UI_PAGE_INPUT_IGNORED = 0,
    UI_PAGE_INPUT_CLAIMED
} ui_page_input_claim_t;

typedef struct
{
    /*
     * BEGIN：接管整组。
     * ONCE：本次操作已处理。
     * 业务失败时也不能回退为全局导航。
     * EN: Claim BEGIN to own the whole sequence, or ONCE to mark a one-shot action handled.
     *     Business failures must not fall through to global navigation.
     */
    ui_page_input_claim_t claim;

    /*
     * APP_ENABLED请求强制完整重绘；仅模型变化由core自动比较区域。
     * EN: APP_ENABLED requests a forced full redraw; core compares model-driven region changes
     *     automatically.
     */
    uint8_t redraw;

    /*
     * UI_PAGE_COUNT表示不请求切页。
     * 其他值表示请求进入对应页面。
     * 当前仅受理成功且已CLAIMED的ONCE/CLICK请求。
     * 页面只填写此字段，不在回调中重入core。
     * 注意：默认值不能填0，0是有效的HOME页面。
     * EN: UI_PAGE_COUNT means no page request; other values request that page. Only successful
     *     CLAIMED ONCE/CLICK actions may request navigation. Set this field instead of
     *     reentering core. Do not default it to zero, because zero is HOME.
     */
    ui_page_id_t requested_page;
} ui_page_input_result_t;

typedef struct
{
    ui_page_id_t id;
    const char *name;
    uint16_t background;

    /*
     * 可为空，只处理页面软件状态。
     * 不初始化硬件、不延时、不自行切换页面。
     * EN: Optional callbacks for page software state only. Do not initialize hardware, delay or
     *     switch pages directly.
     */
    void (*enter)(void);
    void (*leave)(void);

    /*
     * 可为空，同步处理一次触摸事件。
     * 控制通过 app_control 公共接口执行。
     * BEGIN 接管后，后续事件只交给该页。
     * END 必须区分 RELEASE 和异常取消原因。
     * 不保存 event/result 指针，不重入 core/renderer。
     * EN: Optional synchronous event handler. Execute controls through public app_control APIs.
     *     Claiming BEGIN routes the remaining sequence only to this page. Distinguish normal
     *     RELEASE from cancelled END. Do not retain event/result pointers or reenter
     *     core/renderer.
     */
    status_t (*handle_touch)(const app_touch_event_t *event, ui_page_input_result_t *result);

    /*
     * 每段调用一次，只绘制 RAM。
     * 只读本帧模型及 prepare 已准备的页面显示内容。
     * 不访问外设、不读取实时状态、不执行控制业务，
     * 不保留 canvas/model 指针。
     * EN: Called per slice to write RAM only, using this frame's model and prepared cache. No
     *     peripheral access, live state reads, business control or retained canvas/model
     *     pointers.
     */
    status_t (*draw)(ui_canvas_t *canvas, const ui_model_t *model);

    /*
     * 可为空，在新帧开始前调用一次。
     * core 保证上一帧结果已消费，renderer 已空闲。
     * 页面可在这里准备自有字符串和显示状态；
     * 返回 OK 后，这些内容须保持不变，直到该帧结束。
     * 不访问硬件、不保留 model 或栈上数据的指针。
     * 失败时 core 不启动该帧，按现有策略安排重试。
     * EN: Optional once-per-frame preparation after core consumes the old result and the
     *     renderer is idle. Prepare page-owned strings/display values and freeze them until the
     *     batch ends. No hardware access or retained model/stack pointers. Failure prevents
     *     submission and uses core's retry policy.
     */
    status_t (*prepare)(const ui_model_t *model);

    /*
     * 可为空：该页始终全刷。
     * 非空时，仅在上一批完整成功、页面未变且无需强制全刷时调用，
     * 比较已显示模型与候选模型，返回需要重画的页面区域，不含公共顶栏。
     * 在prepare前执行；不改页面缓存，不保留参数，不访问硬件。
     * count=0表示页面内容未变。容量不足/无法表示时返回非OK，core退回全刷。
     * EN: NULL means full refresh only. Otherwise compare displayed and candidate models only
     *     after a successful unchanged-page batch with no forced redraw; return body regions
     *     excluding the common bar. Run before prepare without mutating caches, retaining
     *     pointers or accessing hardware. Zero count means unchanged content; errors/capacity
     *     failures fall back to full refresh.
     */
    status_t (*dirty_regions)(const ui_model_t *previous,
        const ui_model_t *next,
        ui_rect_t *regions,
        uint8_t capacity,
        uint8_t *count);

} ui_page_t;

/*
 * 页面对象集中声明；页面实现各自独立，由 ui_core 注册与调用。
 * EN: Page descriptors are declared together, implemented independently and registered/called by
 *     core.
 */

/*
 * 正式端口主页。
 * 由 ui_core 注册及调用，不需要 main 单独初始化。
 * EN: The formal port HOME page, registered by core; main does not initialize it separately.
 */
extern const ui_page_t g_ui_page_home;

/*
 * 声音/SD和亮度通过APP控制。
 * prepare固定亮度、风扇、温度及健康状态显示内容。
 * draw只读本帧模型与显示缓存，不访问实时硬件。
 * 风扇卡返回跳转请求；屏幕按钮切换自动/常亮。
 * 首帧全刷；后续分顶部总灯、亮度、按钮和下方风扇/温度信息区。
 * 相邻脏区共用风扇页的收集/合并工具，未显示的数据变化不触发刷新。
 * EN: The control center invokes APP for audio, SD and brightness. prepare freezes screen-mode
 *     and common information; draw uses frame/cache only. The fan card requests navigation, and
 *     the screen button selects AUTO/ALWAYS_ON. After the first full frame, compare
 *     health/brightness/buttons/lower-info bands using the shared band collector; invisible data
 *     does not redraw content.
 */
extern const ui_page_t g_ui_page_control;

/*
 * 正式风扇页：
 * OFF/AUTO/MAX三模式，AUTO提供静音/激进选择。
 * 输入通过APP设置策略；prepare生成显示缓存；
 * draw只绘制本帧模型和冻结缓存。
 * 图表只展示不含端口补偿的基础曲线，不支持编辑。
 * 首帧全刷；随后分顶栏、按钮区和曲线区，变化的相邻内容区可合并。
 * 温度/补偿点移动只重画曲线区，AUTO输出变化不重画按钮。
 * 模式/曲线选择变化更新相关区域，无关电压波动不触发内容区重画。
 * EN: OFF/AUTO/MAX fan page; AUTO offers quiet/aggressive profiles. APP owns control policy,
 *     prepare freezes display data, and draw reads only that frame/cache. The graph shows the
 *     uncompensated base curve and is not editable. After the first full frame, compare common
 *     bar/buttons/graph independently and merge adjacent dirty content. Marker movement affects
 *     the graph; AUTO output changes do not redraw buttons. Ignore unrelated voltage changes.
 */
extern const ui_page_t g_ui_page_fan;

#endif /* UI_PAGE_H */