/**
 * 摇杆 → 差速底盘指令的映射。
 *
 * 关键区别（与排球机器人不同）：
 *   排球底盘是麦轮，摇杆方向 = 平移方向。
 *   差速底盘只有"前进/后退"和"原地转向"，没有横向平移。
 *   所以这里 Y 轴 → 线速度 v，X 轴 → 角速度 ω，绝不能用极坐标算方向角。
 */

/** 超过这个比例才产生指令，避免手指轻微抖动就发车。 */
export const DEAD_ZONE = 0.18;

/**
 * 把摇杆偏移量转换成归一化的 v / w。
 *
 * @param {number} offsetX  相对摇杆中心的 X 偏移（右为正），像素
 * @param {number} offsetY  相对摇杆中心的 Y 偏移（下为正，屏幕坐标系），像素
 * @param {number} radius   摇杆可动半径，像素
 * @returns {{active:boolean, v:number, w:number, magnitude:number, handleX:number, handleY:number}}
 *          v / w 为 -1..1 的归一化值，由调用方乘以限速。
 */
export function computeStick(offsetX, offsetY, radius) {
  const safeRadius = Math.max(1, Number(radius) || 1);
  const distance = Math.hypot(offsetX, offsetY);
  const clamped = Math.min(distance, safeRadius);
  const scale = distance > 0 ? clamped / distance : 0;

  // 手柄视觉位置：限制在圆内
  const handleX = offsetX * scale;
  const handleY = offsetY * scale;

  const magnitude = clamped / safeRadius;

  if (magnitude <= DEAD_ZONE) {
    return { active: false, v: 0, w: 0, magnitude: 0, handleX, handleY };
  }

  // 死区外的有效范围重新映射到 0..1，避免越过死区时速度突然跳变
  const reScaled = (magnitude - DEAD_ZONE) / (1 - DEAD_ZONE);

  // 屏幕 Y 向下为正，摇杆向上推应为正速度
  const rawV = -offsetY / safeRadius;
  const rawW = offsetX / safeRadius;

  // 圆形摇杆的斜推：任一轴都不能超过 1，两个分量各自 clamp 即可
  // （不像极坐标需要考虑方向角，差速底盘是轴独立的）
  const v = clampUnit(rawV * reScaled);
  const w = clampUnit(rawW * reScaled);

  return {
    active: true,
    v,
    w,
    magnitude: reScaled,
    handleX,
    handleY,
  };
}

function clampUnit(value) {
  if (!Number.isFinite(value)) {
    return 0;
  }
  return Math.max(-1, Math.min(1, value));
}

/** 让手柄元素跟随摇杆偏移移动（不改 CSS transition 的话这就是唯一动画来源）。 */
export function applyHandleTransform(handleEl, handleX, handleY) {
  if (!handleEl) {
    return;
  }
  handleEl.style.transform = `translate(calc(-50% + ${handleX.toFixed(1)}px), calc(-50% + ${handleY.toFixed(1)}px))`;
}

export function resetHandle(handleEl) {
  if (!handleEl) {
    return;
  }
  handleEl.style.transform = 'translate(-50%, -50%)';
}
