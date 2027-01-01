// ============================================================================
//  Mochi Calc · 软乎乎计算器
//  用 aino v0.5.8（C++17 单头文件 GUI 库）手写的 Q 弹糖果风计算器。
//
//  设计要点：
//   - 所有按钮都是独立弹簧：按下压扁、松开回弹，并带一点左右晃动；
//   - 显示屏里住着一只麻薯小团子，会眨眼、开心、思考、出错时冒汗；
//   - 按下等号会撒出爱心 / 星星 / 彩纸，整个计算器会跟着轻轻晃一下；
//   - 没有动画时完全不请求新帧，只有每 2~4 秒一次眨眼会唤醒重绘。
//
//  性能要点（改之前动画期间能吃掉 94% 单核）：
//   - ui.clear() 开启 aino 的绘制命令记录，每帧只重放真正变化的区域（静置 / 局部动画几乎零成本）；
//   - 所有投影几何固定、0.5px 对齐、画在屏幕空间，阴影掩膜只生成一次之后全走缓存命中；
//   - 按钮 / 显示屏 / 卡片的小晃动用平移或挤压代替旋转（旋转会把圆角填充、文字赶去慢路径）；
//   - 标题胶囊、团子脑袋的小阴影用几层半透明色片近似，不再额外占阴影掩膜；
//   - 背景只画卡片四周露出来的四条裁剪带，被卡片盖住的中部不再白算；
//   - 动画帧率封顶 60fps（cfg.anim_fps），单帧耗时压进 16.7ms 预算内。
// ============================================================================
#define AINO_IMPLEMENTATION
#include "aino.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

// 手机端（Android）：优先保住帧率。整卡摇摆会让卡片内全部图元每帧重新光栅化（几乎整屏），
// 手机 CPU 软光栅扛不住，所以只在桌面保留这个动作；手机仍保留按钮 / 团子 / 显示屏的局部弹跳。
#ifdef AINO_PLATFORM_ANDROID
constexpr bool kMobileUi = true;
#else
constexpr bool kMobileUi = false;
#endif

// ---------------------------------------------------------------------------
//  画布与布局常量（全部使用逻辑像素；窗口固定 420 × 644）
// ---------------------------------------------------------------------------
constexpr float PI = 3.14159265358979323846f;
constexpr int   NUM_KEYS = 20;
constexpr int   KEY_COLS = 4;
constexpr int   KEY_ROWS = 5;
constexpr float KEY_GAP = 11.0f;

constexpr float CARD_X = 18.0f, CARD_Y = 50.0f, CARD_W = 384.0f, CARD_H = 580.0f;
constexpr float DISP_X = 34.0f, DISP_Y = 66.0f, DISP_W = 352.0f, DISP_H = 168.0f;
constexpr float KEY_X = 34.0f, KEY_Y = 250.0f, KEY_W = 352.0f, KEY_H = 362.0f;
constexpr float MASCOT_X = 96.0f, MASCOT_Y = 170.0f;

// ---------------------------------------------------------------------------
//  糖果色板
// ---------------------------------------------------------------------------
namespace Cc {
inline aino::Color hex(uint32_t rgb, int a = 255) { return aino::Color::hex(rgb, static_cast<uint8_t>(a)); }
inline aino::Color rgba(int r, int g, int b, int a) { return aino::Color(r, g, b, static_cast<uint8_t>(a)); }

const aino::Color bgTop       = hex(0xFFF8F2);
const aino::Color bgBot       = hex(0xFFE8EF);
const aino::Color cardTop     = hex(0xFFFEFC);
const aino::Color cardBot     = hex(0xFFF4F2);
const aino::Color cardShadow  = rgba(208, 96, 132, 62);
const aino::Color dispTop     = hex(0xFFE8F0);
const aino::Color dispBot     = hex(0xFFC8DC);
const aino::Color dispShadow  = rgba(204, 84, 124, 46);
const aino::Color cocoa       = hex(0x583145);
const aino::Color cocoaSoft   = hex(0x8F4A65);
const aino::Color greeting    = hex(0xA66980);
const aino::Color errorText   = hex(0xBD3A63);
const aino::Color chipText    = hex(0x964560);
const aino::Color brandSub    = hex(0xB0778C);
const aino::Color berry       = hex(0xFF6F9C);
const aino::Color white       = hex(0xFFFFFF);
const aino::Color mochiTop    = hex(0xFFF5EC);
const aino::Color mochiBot    = hex(0xFFD3D9);
const aino::Color mochiEar    = hex(0xFFD6C9);
const aino::Color mochiInner  = hex(0xFFA7BC);
const aino::Color mochiPaw    = hex(0xFFEADF);
const aino::Color mochiShadow = rgba(188, 68, 106, 46);
const aino::Color cheek       = rgba(255, 118, 150, 88);
const aino::Color strawberry  = hex(0xFF6A92);
const aino::Color strawLeaf   = hex(0x7ED0A2);
const aino::Color sparkGold   = hex(0xFFDD7A);
}  // namespace Cc

// ---------------------------------------------------------------------------
//  弹簧：每个自由度都是独立的阻尼谐振子
// ---------------------------------------------------------------------------
struct Spring {
    float x = 0.0f;
    float v = 0.0f;
    explicit Spring(float init = 0.0f) : x(init) {}

    // 推进 dt 秒；返回 true 表示还在动，需要继续请求动画帧
    bool step(float target, float k, float c, float dt) {
        if (std::fabs(x - target) < 0.0012f && std::fabs(v) < 0.015f) {
            x = target;
            v = 0.0f;
            return false;
        }
        const int n = std::max(1, static_cast<int>(std::ceil(dt / (1.0f / 240.0f))));
        const float h = dt / static_cast<float>(n);
        for (int i = 0; i < n; ++i) {
            const float a = -k * (x - target) - c * v;
            v += a * h;
            x += v * h;
        }
        if (std::fabs(x - target) < 0.0008f && std::fabs(v) < 0.012f) {
            x = target;
            v = 0.0f;
            return false;
        }
        return true;
    }
    void kick(float dv) { v += dv; }
};

// ---------------------------------------------------------------------------
//  通用几何小工具（颜色都带 alpha，可以直接叠加）
// ---------------------------------------------------------------------------
void draw_ellipse(aino::Ui& ui, float cx, float cy, float rx, float ry, const aino::Color& color) {
    if (rx <= 0.0f || ry <= 0.0f || color.a == 0) return;
    if (std::fabs(rx - ry) < 0.04f) {
        ui.fill_circle(cx, cy, rx, color);
        return;
    }
    const int segs = std::clamp(static_cast<int>(std::max(rx, ry) * 1.8f) + 14, 20, 56);
    std::vector<aino::Vec2> pts;
    pts.reserve(static_cast<size_t>(segs));
    for (int i = 0; i < segs; ++i) {
        const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segs);
        pts.push_back({cx + std::cos(a) * rx, cy + std::sin(a) * ry});
    }
    ui.fill_polygon(pts, color);
}

// 椭圆弧线（角度制，屏幕坐标：0° 向右、90° 向下）
void stroke_arc(aino::Ui& ui, float cx, float cy, float rx, float ry,
                float a0, float a1, const aino::Color& color, float width, int segs = 8) {
    aino::Vec2 prev{cx + std::cos(a0 * PI / 180.0f) * rx, cy + std::sin(a0 * PI / 180.0f) * ry};
    for (int i = 1; i <= segs; ++i) {
        const float a = (a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(segs)) * PI / 180.0f;
        aino::Vec2 cur{cx + std::cos(a) * rx, cy + std::sin(a) * ry};
        ui.draw_line(prev.x, prev.y, cur.x, cur.y, color, width);
        prev = cur;
    }
}

// 爱心：两个圆 + 一个倒三角；size 约等于总宽度
void draw_heart(aino::Ui& ui, float cx, float cy, float size, const aino::Color& color, bool gloss = false) {
    if (size <= 0.1f || color.a == 0) return;
    const float r = size * 0.28f;
    ui.fill_circle(cx - size * 0.22f, cy - size * 0.15f, r, color);
    ui.fill_circle(cx + size * 0.22f, cy - size * 0.15f, r, color);
    const std::vector<aino::Vec2> tri = {
        {cx - size * 0.48f, cy - size * 0.02f},
        {cx + size * 0.48f, cy - size * 0.02f},
        {cx, cy + size * 0.47f},
    };
    ui.fill_polygon(tri, color);
    if (gloss) {
        const float ga = static_cast<float>(color.a) * 0.62f;
        ui.fill_circle(cx - size * 0.25f, cy - size * 0.22f, r * 0.32f, Cc::rgba(255, 255, 255, static_cast<int>(ga)));
    }
}

// 四角星（闪光）
void draw_sparkle(aino::Ui& ui, float cx, float cy, float radius, const aino::Color& color, float rotDeg = 0.0f) {
    if (radius <= 0.1f || color.a == 0) return;
    std::vector<aino::Vec2> pts;
    pts.reserve(8);
    const float rot = rotDeg * PI / 180.0f;
    for (int i = 0; i < 8; ++i) {
        const float a = rot + static_cast<float>(i) * PI / 4.0f - PI / 2.0f;
        const float r = (i % 2 == 0) ? radius : radius * 0.30f;
        pts.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
    }
    ui.fill_polygon(pts, color);
}

// 圆环：内圈 + 外圈首尾相连的“开缝环”简单多边形，奇偶规则填充自然成环、中间透出原来的画面。
// 不用 fill_crescent 是因为它只能走即时光栅化，会打断 aino 的绘制命令记录（见 frame 里的 ui.clear）。
void draw_ring(aino::Ui& ui, float cx, float cy, float radius, float thickness, const aino::Color& color) {
    if (radius <= 0.2f || thickness <= 0.2f || color.a == 0) return;
    const float inner = std::max(0.2f, radius - thickness);
    const int segs = std::clamp(static_cast<int>(radius * 1.5f) + 14, 18, 40);
    std::vector<aino::Vec2> pts;
    pts.reserve(static_cast<size_t>(segs) * 2);
    for (int i = 0; i < segs; ++i) {
        const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segs);
        pts.push_back({cx + std::cos(a) * inner, cy + std::sin(a) * inner});
    }
    for (int i = 0; i < segs; ++i) {
        const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segs);
        pts.push_back({cx + std::cos(a) * radius, cy + std::sin(a) * radius});
    }
    ui.fill_polygon(pts, color);
}

// ---------------------------------------------------------------------------
//  计算器内核（简单的即时计算：支持 + − × ÷ % ± 小数点 退格 清零）
// ---------------------------------------------------------------------------
enum KeyCode {
    K_0 = 0, K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9,
    K_DOT, K_ADD, K_SUB, K_MUL, K_DIV, K_EQ, K_PERCENT, K_NEG, K_AC, K_BACK
};
enum class Outcome { None, Edit, Operator, Equals, Clear, Back, Error };

inline bool is_digit_code(int code) { return code >= K_0 && code <= K_9; }
inline bool is_op_code(int code) { return code == K_ADD || code == K_SUB || code == K_MUL || code == K_DIV; }

struct Calculator {
    std::string entry = "0";      // 当前正在显示 / 输入的数字
    double acc = 0.0;             // 左操作数（或上一次结果）
    char pending = 0;             // 待执行的运算符：+ - * /
    bool rhsShown = false;        // 运算符右侧是否已经输入了内容
    bool replace = true;          // 下一次按数字时是否直接替换 entry
    bool justEval = false;        // 刚刚按过等号
    bool error = false;           // 除零 / 溢出错误态
    bool lastComputed = false;    // 本次等号是否真的算了一个式子
    std::string lastExpr;         // 等号后的完整算式，或错误提示

    static std::string fmt(double v) {
        if (!std::isfinite(v)) return "0";
        if (std::fabs(v) < 5e-13) v = 0.0;
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.12g", v);
        return std::string(buf);
    }
    static double num(const std::string& s) { return std::strtod(s.c_str(), nullptr); }
    static int digits_of(const std::string& s) {
        int n = 0;
        for (char ch : s) if (ch >= '0' && ch <= '9') ++n;
        return n;
    }
    static std::string negated(const std::string& s) {
        if (s == "0") return s;
        if (!s.empty() && s[0] == '-') return s.substr(1);
        return "-" + s;
    }
    static std::string glyph(char op) {
        switch (op) {
            case '+': return "+";
            case '-': return "\xE2\x88\x92";  // −
            case '*': return "\xC3\x97";      // ×
            case '/': return "\xC3\xB7";      // ÷
            default: return "";
        }
    }
    static std::string disp_num(const std::string& s) {
        std::string out = s;
        if (!out.empty() && out[0] == '-') out.replace(0, 1, "\xE2\x88\x92");  // 负号换成数学减号
        return out;
    }
    static std::string operand(const std::string& s) {
        if (!s.empty() && s[0] == '-') return "(" + disp_num(s) + ")";
        return disp_num(s);
    }

    void reset() {
        entry = "0";
        acc = 0.0;
        pending = 0;
        rhsShown = false;
        replace = true;
        justEval = false;
        error = false;
        lastComputed = false;
        lastExpr.clear();
    }

    bool apply(char op, double a, double b, double& out, std::string& msg) const {
        if (op == '/' && std::fabs(b) < 1e-12) {
            msg = "除数不能是 0 哦～";
            return false;
        }
        switch (op) {
            case '+': out = a + b; break;
            case '-': out = a - b; break;
            case '*': out = a * b; break;
            case '/': out = a / b; break;
            default: return false;
        }
        if (!std::isfinite(out)) {
            msg = "数字太大啦，装不下～";
            return false;
        }
        return true;
    }

    Outcome fail(const std::string& msg) {
        error = true;
        entry = "0";
        acc = 0.0;
        pending = 0;
        rhsShown = false;
        replace = true;
        justEval = false;
        lastComputed = false;
        lastExpr = msg;
        return Outcome::Error;
    }

    // 小字算式：未求值时显示当前算式；空串交给界面显示问候语
    std::string expression() const {
        if (error) return lastExpr;
        if (pending) {
            std::string s = disp_num(fmt(acc)) + " " + glyph(pending);
            if (rhsShown) s += " " + operand(entry);
            return s;
        }
        if (justEval) return lastExpr;
        return "";
    }

    Outcome press(int code) {
        lastComputed = false;
        if (code == K_AC) {
            reset();
            return Outcome::Clear;
        }
        if (code == K_BACK) {
            if (error || justEval) {
                reset();
                return Outcome::Back;
            }
            if (replace) return Outcome::None;
            if (!entry.empty()) entry.pop_back();
            if (entry.empty() || entry == "-") {
                entry = "0";
                replace = true;
            }
            return Outcome::Back;
        }
        if (error) {
            // 出错后只有重新输入数字能开始新计算；运算符、等号等先忽略
            if (!(is_digit_code(code) || code == K_DOT)) return Outcome::None;
            reset();
        }

        if (is_digit_code(code) || code == K_DOT) {
            if (justEval) reset();
            if (replace) {
                entry = is_digit_code(code) ? std::string(1, static_cast<char>('0' + (code - K_0))) : std::string("0.");
                replace = false;
            } else if (is_digit_code(code)) {
                if (entry == "0") entry = std::string(1, static_cast<char>('0' + (code - K_0)));
                else if (digits_of(entry) < 12) entry.push_back(static_cast<char>('0' + (code - K_0)));
            } else {
                if (entry.find('.') == std::string::npos && digits_of(entry) < 12) entry.push_back('.');
            }
            if (pending) rhsShown = true;
            return Outcome::Edit;
        }

        if (is_op_code(code)) {
            const char op = code == K_ADD ? '+' : code == K_SUB ? '-' : code == K_MUL ? '*' : '/';
            if (pending && rhsShown) {
                double r = 0.0;
                std::string msg;
                if (!apply(pending, acc, num(entry), r, msg)) return fail(msg);
                acc = r;
                entry = fmt(acc);
            } else if (!pending) {
                acc = num(entry);
            }
            // pending 且还没输入右操作数：只是换一个运算符
            pending = op;
            rhsShown = false;
            replace = true;
            justEval = false;
            lastExpr.clear();
            return Outcome::Operator;
        }

        if (code == K_EQ) {
            if (pending) {
                double r = 0.0;
                std::string msg;
                const std::string rhsText = entry;
                if (!apply(pending, acc, num(entry), r, msg)) return fail(msg);
                lastExpr = disp_num(fmt(acc)) + " " + glyph(pending) + " " + operand(rhsText) + " =";
                entry = fmt(r);
                acc = r;
                pending = 0;
                rhsShown = false;
                replace = true;
                justEval = true;
                lastComputed = true;
                return Outcome::Equals;
            }
            if (!justEval) {
                lastExpr = operand(entry) + " =";
                acc = num(entry);
                justEval = true;
                replace = true;
                lastExpr = disp_num(entry) + " =";
            }
            return Outcome::Equals;
        }

        if (code == K_PERCENT) {
            if (justEval) {
                justEval = false;
                lastExpr.clear();
                pending = 0;
                rhsShown = false;
                acc = num(entry);
            }
            entry = fmt(num(entry) / 100.0);
            replace = true;
            if (pending) rhsShown = true;
            return Outcome::Edit;
        }

        if (code == K_NEG) {
            if (justEval) {
                justEval = false;
                lastExpr.clear();
                pending = 0;
                rhsShown = false;
                acc = num(entry);
            }
            if (replace && pending && !rhsShown) {
                // 刚按完运算符就按 ±：把左操作数取反后当作右操作数
                entry = negated(entry);
                rhsShown = true;
                replace = false;
            } else if (replace) {
                if (entry != "0") entry = negated(entry);
                replace = false;
            } else {
                if (entry != "0") entry = negated(entry);
                if (pending) rhsShown = true;
            }
            return Outcome::Edit;
        }
        return Outcome::None;
    }
};

// ---------------------------------------------------------------------------
//  按钮与调色板
// ---------------------------------------------------------------------------
struct Palette {
    aino::Color top;
    aino::Color bottom;
    aino::Color rim;
    aino::Color text;
    aino::Color shadow;
};

Palette make_palette(uint32_t top, uint32_t bottom, uint32_t rim, uint32_t text, int sr, int sg, int sb, int sa) {
    return Palette{Cc::hex(top), Cc::hex(bottom), Cc::hex(rim), Cc::hex(text), Cc::rgba(sr, sg, sb, sa)};
}

struct Button {
    int code = 0;
    std::string label;
    aino::Rect box;
    Palette pal;
    float font = 28.0f;
    Spring sx{1.0f};
    Spring sy{1.0f};
    Spring rot{0.0f};
    Spring lift{0.0f};
    float pulse = 0.0f;   // 键盘按键的短暂按下状态
    bool held = false;    // 当前是否处于按下形态
};

// ---------------------------------------------------------------------------
//  粒子（等号撒花 / 清零泡泡）
// ---------------------------------------------------------------------------
enum class ParticleKind { Heart, Star, Dot, Ring };
struct Particle {
    ParticleKind kind = ParticleKind::Dot;
    float x = 0.0f, y = 0.0f, vx = 0.0f, vy = 0.0f;
    float rot = 0.0f, vr = 0.0f;
    float size = 8.0f;
    float life = 1.0f, maxLife = 1.0f;
    float gravity = 0.0f;
    aino::Color color = Cc::white;
};

// ---------------------------------------------------------------------------
//  应用状态
// ---------------------------------------------------------------------------
struct AppState {
    Calculator calc;
    std::vector<Button> buttons;
    std::array<bool, NUM_KEYS> hover{};
    int activeBtn = -1;
    int equalsIdx = -1;

    // 小团子的弹簧
    Spring mSx{1.0f}, mSy{1.0f}, mRot{0.0f}, mHop{0.0f};
    // 数字、显示屏、整张卡片的弹簧
    Spring resScale{1.0f}, resDy{0.0f};
    Spring dispScale{1.0f}, dispRot{0.0f};
    Spring cardRot{0.0f};

    // 表情计时
    float happyTimer = 0.0f;
    float thinkTimer = 0.0f;
    float errorTimer = 0.0f;

    std::vector<Particle> particles;
    uint32_t rng = 0x1A2B3C4Du;

    // 眨眼调度（真实时间，空闲时靠 request_frame_in 唤醒）
    std::chrono::steady_clock::time_point startTime;
    double nextBlink = 2.2;
    double blinkStart = -1.0;
    int blinkCount = 0;
    bool doubleNext = false;

    AppState() : startTime(std::chrono::steady_clock::now()) { build_buttons(); }

    double now_seconds() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
    }

    void build_buttons() {
        const int codes[NUM_KEYS] = {
            K_AC, K_BACK, K_PERCENT, K_DIV,
            K_7, K_8, K_9, K_MUL,
            K_4, K_5, K_6, K_SUB,
            K_1, K_2, K_3, K_ADD,
            K_NEG, K_0, K_DOT, K_EQ,
        };
        const char* labels[NUM_KEYS] = {
            "AC", "", "%", "\xC3\xB7",
            "7", "8", "9", "\xC3\x97",
            "4", "5", "6", "\xE2\x88\x92",
            "1", "2", "3", "+",
            "\xC2\xB1", "0", ".", "=",
        };

        const Palette digit = make_palette(0xFFFFFF, 0xFFF3F1, 0xF2D2D8, 0x5C3649, 214, 112, 142, 58);
        const Palette ac    = make_palette(0xFFC3D4, 0xFFA7C2, 0xF48BAE, 0x741F44, 238, 115, 158, 74);
        const Palette back  = make_palette(0xFFF0C2, 0xFFE0A0, 0xF4C675, 0x845325, 232, 170, 85, 66);
        const Palette pct   = make_palette(0xDBF0FF, 0xBDE3FF, 0x95C8EF, 0x35618A, 110, 170, 225, 62);
        const Palette div   = make_palette(0xDFD5FF, 0xC9B9FF, 0xAD99EE, 0x52368F, 150, 125, 230, 72);
        const Palette mul   = make_palette(0xFFD1C0, 0xFFB8A2, 0xF49982, 0x8D3B29, 235, 135, 112, 72);
        const Palette sub   = make_palette(0xC1F1E0, 0xA2E3CB, 0x7DD0B4, 0x1F6755, 95, 200, 168, 72);
        const Palette add   = make_palette(0xFFBDD4, 0xFF9FC1, 0xF47CA6, 0x812447, 236, 115, 160, 78);
        const Palette eq    = make_palette(0xFA83AB, 0xF25C91, 0xD94378, 0xFFFFFF, 222, 68, 122, 108);

        const float colW = (KEY_W - KEY_GAP * float(KEY_COLS - 1)) / float(KEY_COLS);
        const float rowH = (KEY_H - KEY_GAP * float(KEY_ROWS - 1)) / float(KEY_ROWS);

        buttons.clear();
        buttons.reserve(NUM_KEYS);
        for (int i = 0; i < NUM_KEYS; ++i) {
            Button b;
            b.code = codes[i];
            b.label = labels[i];
            const int r = i / KEY_COLS, c = i % KEY_COLS;
            b.box = aino::Rect(KEY_X + float(c) * (colW + KEY_GAP), KEY_Y + float(r) * (rowH + KEY_GAP), colW, rowH);
            const int code = codes[i];
            if (is_digit_code(code)) { b.pal = digit; b.font = 29.0f; }
            else if (code == K_DOT) { b.pal = digit; b.font = 34.0f; }
            else if (code == K_AC) { b.pal = ac; b.font = 21.0f; }
            else if (code == K_BACK) { b.pal = back; b.font = 24.0f; }
            else if (code == K_PERCENT) { b.pal = pct; b.font = 25.0f; }
            else if (code == K_DIV) { b.pal = div; b.font = 31.0f; }
            else if (code == K_MUL) { b.pal = mul; b.font = 31.0f; }
            else if (code == K_SUB) { b.pal = sub; b.font = 31.0f; }
            else if (code == K_ADD) { b.pal = add; b.font = 31.0f; }
            else if (code == K_NEG) { b.pal = digit; b.font = 26.0f; }
            else if (code == K_EQ) { b.pal = eq; b.font = 32.0f; equalsIdx = i; }
            buttons.push_back(b);
        }
    }
};

int find_button(const AppState& app, int code) {
    for (int i = 0; i < static_cast<int>(app.buttons.size()); ++i) {
        if (app.buttons[static_cast<size_t>(i)].code == code) return i;
    }
    return -1;
}

float rnd01(AppState& app) {
    app.rng ^= app.rng << 13;
    app.rng ^= app.rng >> 17;
    app.rng ^= app.rng << 5;
    return static_cast<float>(app.rng & 0xFFFFFFu) / 16777216.0f;
}
float rnd_range(AppState& app, float a, float b) { return a + (b - a) * rnd01(app); }

void spawn_burst(AppState& app, int count, float cx, float cy, float spread, float speedMin, float speedMax) {
    const aino::Color cols[6] = {
        Cc::hex(0xFF6F9C), Cc::hex(0xFFAFC7), Cc::hex(0xFFD26B),
        Cc::hex(0xB7A4FF), Cc::hex(0x7FDCC0), Cc::hex(0xFFFFFF),
    };
    for (int i = 0; i < count; ++i) {
        Particle p;
        const float pick = rnd01(app);
        if (pick < 0.36f) p.kind = ParticleKind::Heart;
        else if (pick < 0.72f) p.kind = ParticleKind::Star;
        else if (pick < 0.90f) p.kind = ParticleKind::Dot;
        else p.kind = ParticleKind::Ring;

        p.size = p.kind == ParticleKind::Dot ? rnd_range(app, 3.5f, 6.5f)
               : p.kind == ParticleKind::Ring ? rnd_range(app, 7.0f, 11.0f)
               : rnd_range(app, 9.0f, 15.5f);
        p.x = cx + rnd_range(app, -spread, spread);
        p.y = cy + rnd_range(app, -spread * 0.45f, spread * 0.35f);
        const float ang = -PI / 2.0f + rnd_range(app, -1.05f, 1.05f);
        const float spd = rnd_range(app, speedMin, speedMax);
        p.vx = std::cos(ang) * spd;
        p.vy = std::sin(ang) * spd;
        p.gravity = 360.0f;
        p.rot = rnd_range(app, -25.0f, 25.0f);
        p.vr = rnd_range(app, -260.0f, 260.0f);
        p.life = p.maxLife = rnd_range(app, 0.75f, 1.25f);
        p.color = cols[static_cast<int>(rnd01(app) * 5.999f) % 6];
        p.color.a = 238;
        app.particles.push_back(p);
    }
    if (app.particles.size() > 90) {
        app.particles.erase(app.particles.begin(), app.particles.begin() + static_cast<long>(app.particles.size() - 90));
    }
}

void spawn_bubbles(AppState& app, int count, float cx, float cy, float spread) {
    const uint32_t cols[4] = {0xFFFFFF, 0xFFC7DA, 0xFFFFFF, 0xFFE2A8};
    for (int i = 0; i < count; ++i) {
        Particle p;
        p.kind = (i % 3 == 0) ? ParticleKind::Dot : ParticleKind::Ring;
        p.size = p.kind == ParticleKind::Dot ? rnd_range(app, 4.0f, 7.0f) : rnd_range(app, 9.0f, 17.0f);
        p.x = cx + rnd_range(app, -spread, spread);
        p.y = cy + rnd_range(app, -28.0f, 28.0f);
        p.vx = rnd_range(app, -46.0f, 46.0f);
        p.vy = rnd_range(app, -95.0f, -35.0f);
        p.gravity = -26.0f;
        p.vr = 0.0f;
        p.life = p.maxLife = rnd_range(app, 0.65f, 1.05f);
        p.color = Cc::hex(cols[i % 4], 215);
        app.particles.push_back(p);
    }
}

// ---------------------------------------------------------------------------
//  按钮动作触发：计算 + 各种 Q 弹反馈
// ---------------------------------------------------------------------------
void execute_action(AppState& app, int code, int btnIdx) {
    (void)btnIdx;
    const Outcome out = app.calc.press(code);
    if (out != Outcome::Error) app.errorTimer = 0.0f;
    const double now = app.now_seconds();

    switch (out) {
        case Outcome::Clear: {
            app.happyTimer = 0.0f;
            app.thinkTimer = 0.0f;
            app.mHop.kick(-125.0f);
            app.mRot.kick(-170.0f);
            app.mSy.kick(1.8f);
            app.mSx.kick(-1.4f);
            app.dispScale.kick(2.0f);
            app.resScale.kick(2.0f);
            app.resDy.kick(-14.0f);
            app.cardRot.kick(-36.0f);
            spawn_bubbles(app, 7, 210.0f, 150.0f, 84.0f);
            app.blinkStart = -1.0;
            app.nextBlink = now + 1.7;
            break;
        }
        case Outcome::Back: {
            app.resScale.kick(1.4f);
            app.mRot.kick(-36.0f);
            app.mHop.kick(-26.0f);
            app.mSy.kick(0.9f);
            app.dispScale.kick(0.6f);
            break;
        }
        case Outcome::Edit: {
            app.resScale.kick(2.2f);
            app.resDy.kick(-9.0f);
            app.mSy.kick(1.25f);
            app.mSx.kick(-1.05f);
            app.mHop.kick(-34.0f);
            if (code == K_PERCENT || code == K_NEG) {
                app.thinkTimer = std::max(app.thinkTimer, 0.22f);
                app.mRot.kick(26.0f);
            }
            break;
        }
        case Outcome::Operator: {
            app.thinkTimer = 0.30f;
            app.happyTimer = 0.0f;
            app.resScale.kick(1.6f);
            app.resDy.kick(-7.0f);
            app.mRot.kick(56.0f);
            app.mHop.kick(-30.0f);
            app.mSy.kick(1.0f);
            app.mSx.kick(-0.8f);
            app.dispScale.kick(0.9f);
            break;
        }
        case Outcome::Equals: {
            app.thinkTimer = 0.0f;
            app.blinkStart = -1.0;
            app.nextBlink = now + 2.0;
            if (app.calc.lastComputed) {
                app.happyTimer = 1.05f;
                app.resScale.kick(5.0f);
                app.resDy.kick(-38.0f);
                app.mHop.kick(-240.0f);
                app.mSy.kick(2.6f);
                app.mSx.kick(-2.4f);
                app.mRot.kick(22.0f);
                app.dispScale.kick(2.0f);
                app.dispRot.kick(12.0f);
                app.cardRot.kick(20.0f);
                spawn_burst(app, 16, 292.0f, 162.0f, 62.0f, 150.0f, 330.0f);
                if (app.equalsIdx >= 0) {
                    const aino::Rect& eb = app.buttons[static_cast<size_t>(app.equalsIdx)].box;
                    spawn_burst(app, 6, eb.cx(), eb.y - 8.0f, 16.0f, 120.0f, 250.0f);
                }
            } else {
                app.happyTimer = 0.55f;
                app.resScale.kick(3.0f);
                app.resDy.kick(-18.0f);
                app.mHop.kick(-90.0f);
                app.mSy.kick(1.6f);
                app.mSx.kick(-1.4f);
                spawn_burst(app, 5, 292.0f, 164.0f, 44.0f, 110.0f, 220.0f);
            }
            break;
        }
        case Outcome::Error: {
            app.happyTimer = 0.0f;
            app.thinkTimer = 0.0f;
            app.errorTimer = 1.5f;
            app.blinkStart = -1.0;
            app.nextBlink = now + 2.0;
            app.dispRot.kick(135.0f);
            app.dispScale.kick(1.5f);
            app.cardRot.kick(78.0f);
            app.mRot.kick(-165.0f);
            app.mSy.kick(-1.6f);
            app.mSx.kick(1.4f);
            app.mHop.kick(-62.0f);
            app.resScale.kick(2.2f);
            break;
        }
        case Outcome::None:
            break;
    }
}

// ---------------------------------------------------------------------------
//  背景、标题
// ---------------------------------------------------------------------------
// 整幅背景：渐变 + 光斑 + 小装饰。只会在四条裁剪带里被调用（见 draw_background）。
void draw_background_full(aino::Ui& ui) {
    ui.fill_rect_grad({0.0f, 0.0f, 420.0f, 644.0f}, Cc::bgTop, Cc::bgBot, 0.0f);

    // 柔和的粉彩光斑：大部分被卡片盖住，只从四周边缘透出来
    ui.fill_circle(42.0f, 78.0f, 92.0f, Cc::rgba(255, 202, 219, 178));
    ui.fill_circle(396.0f, 104.0f, 86.0f, Cc::rgba(222, 210, 255, 155));
    ui.fill_circle(-6.0f, 424.0f, 76.0f, Cc::rgba(198, 240, 227, 178));
    ui.fill_circle(428.0f, 520.0f, 92.0f, Cc::rgba(255, 226, 168, 162));
    ui.fill_circle(210.0f, -18.0f, 170.0f, Cc::rgba(255, 255, 255, 105));

    // 飘在边缘的小圆点
    ui.fill_circle(9.0f, 252.0f, 5.0f, Cc::rgba(255, 162, 190, 190));
    ui.fill_circle(414.0f, 300.0f, 4.0f, Cc::rgba(255, 255, 255, 215));
    ui.fill_circle(8.0f, 588.0f, 4.5f, Cc::rgba(255, 213, 128, 200));
    ui.fill_circle(412.0f, 616.0f, 6.0f, Cc::rgba(183, 160, 255, 160));
    ui.fill_circle(408.0f, 34.0f, 3.0f, Cc::rgba(255, 255, 255, 200));
    ui.fill_circle(14.0f, 34.0f, 3.2f, Cc::rgba(255, 224, 138, 220));

    // 闪光与爱心
    draw_sparkle(ui, 407.0f, 240.0f, 7.5f, Cc::rgba(255, 255, 255, 225), 0.0f);
    draw_sparkle(ui, 9.0f, 498.0f, 8.0f, Cc::hex(0xFFE08A, 235), 12.0f);
    draw_sparkle(ui, 412.0f, 460.0f, 6.0f, Cc::hex(0xFFC4D6, 220), -10.0f);
    draw_heart(ui, 10.0f, 334.0f, 12.0f, Cc::hex(0xFFA3BF, 225), false);
    draw_heart(ui, 410.0f, 584.0f, 11.0f, Cc::hex(0xFF8FB0, 220), false);
    draw_sparkle(ui, 56.0f, 624.0f, 6.0f, Cc::rgba(255, 255, 255, 210), 0.0f);
}

// 背景实际只在卡片四周露出一圈。整幅画渐变和几颗大光斑时，卡片下面那一大片（约占 4/5）
// 画完就被不透明的卡片严严实实盖住，纯属白干 —— 在 1.5× DPI 下每帧多算 ~50 万像素。
// 这里把背景拆成四条互不重叠的裁剪带（上 / 下 / 左 / 右），只画露出来的部分；
// 中间被跳过的那块紧贴卡片内部（离边 46px > 圆角 42px），左右两带还各往卡片里多探 3px，
// 保证卡片边缘抗锯齿那 1~2px 混色时底下仍然是真正的背景色，所以观感完全一致。
void draw_background(aino::Ui& ui) {
    const float top = CARD_Y + 46.0f;                 // 上带下沿：已在卡片圆角之下
    const float bot = CARD_Y + CARD_H - 46.0f;        // 下带上沿
    const float left = CARD_X + 3.0f;                 // 左带右沿：探进卡片内部 3px
    const float right = CARD_X + CARD_W - 3.0f;       // 右带左沿
    const aino::Rect bands[4] = {
        {0.0f, 0.0f, 420.0f, top},
        {0.0f, bot, 420.0f, 644.0f - bot},
        {0.0f, top, left, bot - top},
        {right, top, 420.0f - right, bot - top},
    };
    for (const aino::Rect& band : bands) {
        ui.push_clip(band);
        draw_background_full(ui);
        ui.pop_clip();
    }
}

void draw_logo(aino::Ui& ui, float cx, float cy, float s) {
    for (float side : {-1.0f, 1.0f}) {
        draw_ellipse(ui, cx + side * 6.8f * s, cy - 6.8f * s, 5.4f * s, 5.4f * s, Cc::mochiEar);
        draw_ellipse(ui, cx + side * 6.8f * s, cy - 6.6f * s, 2.7f * s, 2.7f * s, Cc::mochiInner);
    }
    const aino::Rect head = aino::Rect::centered(cx, cy + 1.4f * s, 21.0f * s, 18.5f * s);
    ui.drop_shadow(head, 8.6f * s, 4.0f * s, Cc::rgba(188, 68, 106, 46), 1.6f * s);
    ui.fill_rect_grad(head, Cc::mochiTop, Cc::mochiBot, 8.6f * s);
    for (float side : {-1.0f, 1.0f}) {
        ui.fill_circle(cx + side * 4.2f * s, cy + 0.6f * s, 1.45f * s, Cc::cocoa);
        ui.fill_circle(cx + side * 4.2f * s - 0.45f * s, cy + 0.15f * s, 0.45f * s, Cc::rgba(255, 255, 255, 220));
        draw_ellipse(ui, cx + side * 7.8f * s, cy + 4.8f * s, 2.2f * s, 1.4f * s, Cc::rgba(255, 118, 150, 95));
    }
}

void draw_title(aino::Ui& ui) {
    draw_logo(ui, 33.0f, 28.0f, 0.92f);

    aino::Style brand;
    brand.font(23.0f);
    brand.left();
    const float brandW = ui.text_width("Mochi Calc", 23.0f);
    ui.draw_text("Mochi Calc", {52.0f, 9.0f, brandW + 12.0f, 38.0f}, Cc::cocoa, brand);

    aino::Style sub;
    sub.font(12.0f);
    sub.left();
    ui.draw_text("\xE8\xBD\xAF\xE4\xB9\x8E\xE4\xB9\x8E\xE8\xAE\xA1\xE7\xAE\x97\xE5\x99\xA8",
                 {52.0f + brandW + 8.0f, 14.0f, 100.0f, 28.0f}, Cc::brandSub, sub);

    // 右上角的 Q 弹模式标签
    const aino::Rect tag{300.0f, 15.0f, 98.0f, 26.0f};
    // 轻投影用一条纯色圆角片近似：不再占用一张实时模糊阴影掩膜
    ui.fill_rect(tag.offset(0.0f, 2.0f), Cc::rgba(214, 110, 144, 30), 13.0f);
    ui.fill_rect(tag, Cc::rgba(255, 255, 255, 196), 13.0f);
    ui.stroke_rect(tag.inset(0.5f), Cc::rgba(255, 214, 226, 220), 12.5f, 1.0f);
    ui.fill_circle(tag.x + 15.0f, tag.cy(), 3.4f, Cc::berry);
    aino::Style ts;
    ts.font(12.0f);
    ts.left();
    ui.draw_text("Q\xE5\xBC\xB9\xE6\xA8\xA1\xE5\xBC\x8F ON", {tag.x + 23.0f, tag.y, tag.w - 28.0f, tag.h}, Cc::hex(0xC84877), ts);
}

// ---------------------------------------------------------------------------
//  卡片背板
// ---------------------------------------------------------------------------
// 卡片投影：画在屏幕空间（不随卡片摇摆）、几何固定。
// aino 的阴影掩膜缓存只有 4 个槽位，几何一变就得整张重算；固定下来后首帧算一次，之后每帧都是缓存命中。
void draw_card_shadow(aino::Ui& ui) {
    ui.drop_shadow({CARD_X, CARD_Y, CARD_W, CARD_H}, 42.0f, 26.0f, Cc::cardShadow, 12.0f);
}

void draw_card_back(aino::Ui& ui) {
    const aino::Rect card{CARD_X, CARD_Y, CARD_W, CARD_H};
    ui.fill_rect_grad(card, Cc::cardTop, Cc::cardBot, 42.0f);
    ui.stroke_rect(card.inset(0.8f), Cc::rgba(255, 255, 255, 238), 41.2f, 1.6f);
    ui.stroke_rect_top(card.inset(2.4f), Cc::rgba(255, 255, 255, 225), 39.8f, 2.6f, 30.0f);
    ui.inner_shadow(card, Cc::rgba(232, 150, 170, 26), 42.0f, 18.0f, -6.0f);

    // 卡片顶部中央的小爱心搭扣（贴纸式投影：一圈放大的半透明爱心垫在下面）
    const float hx = 210.0f, hy = 56.0f;
    draw_heart(ui, hx, hy + 2.2f, 23.0f, Cc::rgba(190, 60, 100, 40), false);
    draw_heart(ui, hx, hy, 21.0f, Cc::hex(0xFF82A8), true);
}

// ---------------------------------------------------------------------------
//  麻薯小团子
// ---------------------------------------------------------------------------
void draw_mascot(aino::Ui& ui, const AppState& app, float blink) {
    const bool happy = app.happyTimer > 0.0f;
    const bool error = app.errorTimer > 0.0f;
    const bool think = app.thinkTimer > 0.0f && !happy && !error;

    const float cx = MASCOT_X;
    const float cy0 = MASCOT_Y + app.mHop.x;
    const float sx = app.mSx.x;
    const float sy = app.mSy.x;
    const float rmin = std::min(sx, sy);

    auto X = [&](float dx) { return cx + dx * sx; };
    auto Y = [&](float dy) { return cy0 + dy * sy; };

    aino::Transform mt;
    mt.origin = {cx, cy0};
    mt.rotate = app.mRot.x;
    ui.push_transform(mt);

    // 耳朵（先画，藏在脑袋后面）
    for (float side : {-1.0f, 1.0f}) {
        draw_ellipse(ui, X(side * 25.0f), Y(-28.0f), 14.5f * sx, 14.5f * sy, Cc::mochiEar);
        draw_ellipse(ui, X(side * 25.0f), Y(-27.0f), 7.4f * sx, 7.4f * sy, Cc::mochiInner);
    }

    // 小爪爪
    for (float side : {-1.0f, 1.0f}) {
        draw_ellipse(ui, X(side * 20.0f), Y(33.0f), 10.0f * sx, 7.4f * sy, Cc::mochiPaw);
        draw_ellipse(ui, X(side * 20.0f), Y(34.5f), 4.4f * sx, 2.6f * sy, Cc::rgba(255, 176, 176, 120));
    }

    // 脑袋：圆角方形 + 奶油渐变
    // 投影用三层半透明椭圆近似：不再每帧算模糊阴影（还会挤掉其它阴影的掩膜缓存），并且能跟着团子一起挤压变形
    const aino::Rect head = aino::Rect::centered(cx, cy0, 68.0f * sx, 62.0f * sy);
    draw_ellipse(ui, X(0.0f), Y(20.5f), 35.0f * sx, 11.5f * sy, Cc::rgba(188, 68, 106, 14));
    draw_ellipse(ui, X(0.0f), Y(20.5f), 30.5f * sx, 9.5f * sy, Cc::rgba(188, 68, 106, 18));
    draw_ellipse(ui, X(0.0f), Y(20.0f), 25.0f * sx, 7.0f * sy, Cc::rgba(188, 68, 106, 22));
    ui.fill_rect_grad(head, Cc::mochiTop, Cc::mochiBot, 29.0f * rmin);
    // 用 stroke_rect_s 而不是 stroke_rect：后者在旋转变换下会退回即时光栅化（打断命令记录）
    ui.stroke_rect_s(head.inset(0.6f), Cc::rgba(255, 255, 255, 155), 28.4f * rmin, 1.2f, -1.0f);
    draw_ellipse(ui, X(-15.0f), Y(-19.5f), 10.0f * sx, 4.4f * sy, Cc::rgba(255, 255, 255, 92));

    // 腮红
    for (float side : {-1.0f, 1.0f}) {
        draw_ellipse(ui, X(side * 23.0f), Y(8.5f), 8.2f * sx, 5.6f * sy, Cc::cheek);
        draw_ellipse(ui, X(side * 23.5f), Y(8.5f), 4.0f * sx, 2.6f * sy, Cc::rgba(255, 105, 140, 82));
    }

    // 眼睛
    if (happy) {
        // 开心：弯弯的 ^ ^
        for (float side : {-1.0f, 1.0f}) {
            stroke_arc(ui, X(side * 14.0f), Y(-1.5f), 5.8f * sx, 5.2f * sy, 200.0f, 340.0f, Cc::cocoa, 2.9f * rmin, 8);
        }
    } else if (error) {
        // 出错：> <
        const float ex = 14.0f;
        ui.draw_line(X(-ex - 6.0f), Y(-8.0f), X(-ex + 4.0f), Y(-2.5f), Cc::cocoa, 2.9f * rmin);
        ui.draw_line(X(-ex + 4.0f), Y(-2.5f), X(-ex - 6.0f), Y(3.0f), Cc::cocoa, 2.9f * rmin);
        ui.draw_line(X(ex + 6.0f), Y(-8.0f), X(ex - 4.0f), Y(-2.5f), Cc::cocoa, 2.9f * rmin);
        ui.draw_line(X(ex - 4.0f), Y(-2.5f), X(ex + 6.0f), Y(3.0f), Cc::cocoa, 2.9f * rmin);
    } else {
        // 普通 / 思考：黑豆眼，周期性眨眼
        const float eyeRy = 4.8f * sy * (1.0f - 0.90f * blink);
        for (float side : {-1.0f, 1.0f}) {
            draw_ellipse(ui, X(side * 14.0f), Y(-3.0f), 4.3f * sx, std::max(0.55f, eyeRy), Cc::hex(0x4C2A3D));
            if (blink < 0.35f) {
                ui.fill_circle(X(side * 14.0f) - 1.4f * sx, Y(-3.0f) - 1.6f * sy, 1.35f * rmin, Cc::rgba(255, 255, 255, 238));
            }
        }
    }

    // 嘴巴
    if (happy) {
        draw_ellipse(ui, X(0.0f), Y(11.5f), 8.2f * sx, 7.6f * sy, Cc::hex(0x74334C));
        draw_ellipse(ui, X(0.0f), Y(14.6f), 4.8f * sx, 3.1f * sy, Cc::hex(0xFF8FAE));
    } else if (error) {
        stroke_arc(ui, X(0.0f), Y(14.5f), 6.2f * sx, 4.2f * sy, 200.0f, 340.0f, Cc::cocoa, 2.6f * rmin, 8);
    } else if (think) {
        draw_ellipse(ui, X(0.0f), Y(11.8f), 3.2f * sx, 3.9f * sy, Cc::hex(0x74334C));
    } else {
        // 猫猫嘴 ω：两个相连的小 U
        stroke_arc(ui, X(-3.2f), Y(9.2f), 3.2f * sx, 3.3f * sy, 0.0f, 172.0f, Cc::hex(0x6A3B50), 2.4f * rmin, 7);
        stroke_arc(ui, X(3.2f), Y(9.2f), 3.2f * sx, 3.3f * sy, 8.0f, 180.0f, Cc::hex(0x6A3B50), 2.4f * rmin, 7);
    }

    // 头顶的小草莓发夹
    const float clipX = X(23.0f), clipY = Y(-24.0f);
    draw_ellipse(ui, clipX - 3.0f * sx, clipY - 6.6f * sy, 4.2f * sx, 2.3f * sy, Cc::strawLeaf);
    draw_ellipse(ui, clipX + 2.4f * sx, clipY - 7.2f * sy, 4.0f * sx, 2.2f * sy, Cc::strawLeaf);
    ui.fill_circle(clipX, clipY - 8.8f * sy, 1.4f * rmin, Cc::hex(0x5DB989));
    draw_heart(ui, clipX, clipY, 15.0f * rmin, Cc::strawberry, true);
    ui.fill_circle(clipX - 2.3f * sx, clipY - 0.6f * sy, 0.85f * rmin, Cc::rgba(255, 255, 255, 205));
    ui.fill_circle(clipX + 2.1f * sx, clipY + 0.3f * sy, 0.85f * rmin, Cc::rgba(255, 255, 255, 205));
    ui.fill_circle(clipX - 0.2f * sx, clipY + 3.2f * sy, 0.85f * rmin, Cc::rgba(255, 255, 255, 205));

    // 出错时挂在耳边的小汗珠
    if (error) {
        const float t = app.errorTimer;
        const float dropAlpha = std::min(1.0f, t / 0.35f);
        const float wob = std::sin(t * 16.0f) * 1.6f;
        const float dx = X(37.5f), dy = Y(-35.0f) + wob;
        const aino::Color dc = Cc::rgba(139, 210, 255, static_cast<int>(232.0f * dropAlpha));
        ui.fill_circle(dx, dy + 3.2f, 3.6f, dc);
        const std::vector<aino::Vec2> drop = {{dx - 3.6f, dy + 2.2f}, {dx, dy - 6.6f}, {dx + 3.6f, dy + 2.2f}};
        ui.fill_polygon(drop, dc);
        ui.fill_circle(dx - 1.1f, dy + 2.0f, 1.0f, Cc::rgba(255, 255, 255, static_cast<int>(185.0f * dropAlpha)));
    }

    ui.pop_transform();
}

// ---------------------------------------------------------------------------
//  显示屏：果冻底 + 算式 + 大数字 + 小团子
// ---------------------------------------------------------------------------
// 屏幕投影：画在屏幕空间、几何固定，阴影掩膜只需生成一次
void draw_display_shadow(aino::Ui& ui) {
    ui.drop_shadow({DISP_X, DISP_Y, DISP_W, DISP_H}, 32.0f, 12.0f, Cc::dispShadow, 5.0f);
}

void draw_display(aino::Ui& ui, const AppState& app, float blink) {
    const aino::Rect disp{DISP_X, DISP_Y, DISP_W, DISP_H};

    aino::Transform dt;
    dt.origin = {disp.cx(), disp.cy()};
    // 果冻屏的“晃动”用水平平移代替旋转：旋转会把 fills / 文字全部赶到多边形慢路径上。
    // 手机端跳过整块屏幕的缩放：屏幕底板的渐变 / 内阴影 / 高光都是重活，缩放会让整块屏幕
    // 每帧重新光栅化；手机只保留大数字弹跳（resScale）、团子表情和按键回弹，伤害面积少一半以上。
    dt.translate = kMobileUi ? aino::Vec2{0.0f, 0.0f} : aino::Vec2{app.dispRot.x * 1.2f, 0.0f};
    dt.scale = kMobileUi ? 1.0f : app.dispScale.x;
    ui.push_transform(dt);

    ui.fill_rect_grad(disp, Cc::dispTop, Cc::dispBot, 32.0f);

    // 屏幕里的装饰泡泡
    ui.push_clip(disp.inset(1.0f));
    ui.fill_circle(disp.right() - 34.0f, disp.top() + 16.0f, 66.0f, Cc::rgba(255, 255, 255, 44));
    ui.fill_circle(disp.left() + 8.0f, disp.bottom() - 14.0f, 46.0f, Cc::rgba(255, 140, 175, 46));
    ui.fill_circle(disp.right() - 78.0f, disp.bottom() + 12.0f, 34.0f, Cc::rgba(255, 255, 255, 32));
    ui.pop_clip();

    ui.inner_shadow(disp, Cc::rgba(176, 62, 102, 46), 32.0f, 13.0f, 4.0f);
    ui.stroke_rect_top(disp.inset(1.2f), Cc::rgba(255, 255, 255, 198), 30.8f, 2.0f, 24.0f);
    ui.stroke_rect(disp.inset(0.7f), Cc::rgba(255, 255, 255, 92), 31.3f, 1.0f);

    // 内容裁剪在屏幕内部，弹跳 / 放大时不会溢出圆角
    ui.push_clip(disp.inset(2.0f));

    // 左上角的小标签
    {
        const std::string chipText = "MOCHI \xC2\xB7 \xE8\xBD\xAF\xE4\xB9\x8E\xE4\xB9\x8E";
        const float cw = ui.text_width(chipText, 11.0f) + 22.0f;
        const aino::Rect chip{disp.x + 18.0f, disp.y + 12.0f, cw, 22.0f};
        ui.fill_rect(chip, Cc::rgba(255, 255, 255, 112), 11.0f);
        ui.stroke_rect(chip.inset(0.5f), Cc::rgba(255, 255, 255, 155), 10.5f, 1.0f);
        aino::Style cs;
        cs.font(11.0f);
        cs.center();
        ui.draw_text(chipText, chip.offset(0.0f, -0.4f), Cc::chipText, cs);
    }

    // 右上角的星星点缀
    draw_sparkle(ui, disp.right() - 28.0f, disp.y + 30.0f, 7.0f, Cc::rgba(255, 255, 255, 220), 0.0f);
    draw_sparkle(ui, disp.right() - 46.0f, disp.y + 22.0f, 3.6f, Cc::rgba(255, 255, 255, 170), 15.0f);

    // 算式 / 问候语
    {
        std::string expr = app.calc.expression();
        const bool greeting = expr.empty();
        if (greeting) expr = "\xE4\xBB\x8A\xE5\xA4\xA9\xE4\xB9\x9F\xE8\xA6\x81\xE8\xBD\xAF\xE4\xB9\x8E\xE4\xB9\x8E\xE5\x91\x80\xEF\xBD\x9E";
        const float boxW = 218.0f;
        float fs = greeting ? 13.5f : 15.0f;
        const float tw = ui.text_width(expr, fs);
        if (tw > boxW) fs = std::max(10.0f, fs * boxW / tw);
        aino::Style es;
        es.font(fs);
        es.right();
        const aino::Color ec = app.calc.error ? Cc::errorText : (greeting ? Cc::greeting : Cc::cocoaSoft);
        ui.draw_text(expr, {150.0f, 102.0f, boxW, 22.0f}, ec, es);
    }

    // 小团子
    draw_mascot(ui, app, blink);

    // 大数字
    {
        const std::string txt = app.calc.entry;
        const float boxW = 218.0f, boxH = 92.0f;
        float fs = 52.0f;
        const float tw = ui.text_width(txt, fs);
        if (tw > boxW - 6.0f) fs = std::max(25.0f, fs * (boxW - 6.0f) / tw);
        aino::Style rs;
        rs.font(fs);
        rs.right();
        const aino::Rect rbox{150.0f, 126.0f, boxW, boxH};

        aino::Transform rt;
        rt.origin = {rbox.right(), rbox.cy()};
        rt.scale = app.resScale.x;
        rt.translate = {0.0f, app.resDy.x};
        ui.push_transform(rt);
        ui.draw_text(txt, rbox.offset(0.0f, 2.4f), Cc::rgba(255, 255, 255, 150), rs);
        ui.draw_text(txt, rbox, app.calc.error ? Cc::errorText : Cc::cocoa, rs);
        ui.pop_transform();
    }

    ui.pop_clip();
    ui.pop_transform();
}

// ---------------------------------------------------------------------------
//  单个糖果按钮
// ---------------------------------------------------------------------------
void draw_backspace_icon(aino::Ui& ui, const Button& b, const aino::Rect& r, const aino::Color& cut) {
    const float cx = r.cx(), cy = r.cy() - 0.5f;
    const std::vector<aino::Vec2> tag = {
        {cx - 12.5f, cy}, {cx - 4.5f, cy - 8.8f}, {cx + 12.0f, cy - 8.8f},
        {cx + 12.0f, cy + 8.8f}, {cx - 4.5f, cy + 8.8f},
    };
    ui.fill_polygon(tag, Cc::rgba(255, 255, 255, 110));
    const std::vector<aino::Vec2> tag2 = {
        {cx - 12.0f, cy - 0.8f}, {cx - 4.4f, cy - 9.5f}, {cx + 12.0f, cy - 9.5f},
        {cx + 12.0f, cy + 8.0f}, {cx - 4.4f, cy + 8.0f},
    };
    ui.fill_polygon(tag2, b.pal.text);
    const float x0 = cx - 3.8f, x1 = cx + 3.4f, y0 = cy - 3.8f, y1 = cy + 3.6f;
    ui.draw_line(x0, y0, x1, y1, cut, 2.7f);
    ui.draw_line(x1, y0, x0, y1, cut, 2.7f);
}

// 按钮投影：画在屏幕空间里、几何固定（按 0.5px 对齐 + 固定的圆角 / 模糊 / 偏移）。
// 20 个按钮因此共用同一张阴影掩膜；按压、悬停的弹簧只作用于按钮本体，投影留在原地。
void draw_button_shadow(aino::Ui& ui, const Button& b) {
    const float sx = std::floor(b.box.x) + 0.5f;
    const float sy = std::floor(b.box.y) + 0.5f;
    ui.drop_shadow({sx, sy, b.box.w, b.box.h}, 23.0f, 9.0f, b.pal.shadow, 5.6f);
}

void draw_button(aino::Ui& ui, const Button& b, bool hover) {
    const float cx = b.box.cx(), cy = b.box.cy();
    const float sx = b.sx.x, sy = b.sy.x;
    aino::Rect r = aino::Rect::centered(cx, cy, b.box.w * sx, b.box.h * sy);
    const float rad = std::min(23.0f * std::min(sx, sy), std::min(r.w, r.h) * 0.5f);

    aino::Transform t;
    t.origin = {cx, cy};
    // 弹簧 rot 换成一点点水平“歪头”位移：真正的旋转会让圆角填充 / 文字退回多边形 / 旋转文字慢路径
    t.translate = {b.rot.x * 0.45f, b.lift.x};
    ui.push_transform(t);

    const bool held = b.held;
    aino::Color top = b.pal.top, bot = b.pal.bottom, rim = b.pal.rim;
    if (held) {
        top = top.darken(0.055f);
        bot = bot.darken(0.085f);
        rim = rim.darken(0.05f);
    } else if (hover) {
        top = top.mix(Cc::white, 0.22f);
        bot = bot.mix(Cc::white, 0.13f);
    }

    // 底部厚度（软糖侧面）
    ui.fill_rect_grad(r.offset(0.0f, 3.0f), rim.lighten(0.10f), rim.darken(0.06f), rad);

    // 正面
    ui.fill_rect_grad(r, top, bot, rad);

    // 顶部高光 + 左上角果冻反光
    ui.stroke_rect_top(r.inset(1.2f), Cc::rgba(255, 255, 255, held ? 118 : 168), std::max(1.0f, rad - 1.2f),
                       1.8f, std::min(20.0f, r.h * 0.34f));
    const float gx = r.x + r.w * 0.15f, gy = r.y + 7.4f;
    ui.fill_rect({gx, gy, r.w * 0.25f, 3.6f}, Cc::rgba(255, 255, 255, held ? 68 : 118), 1.8f);
    ui.fill_circle(gx + r.w * 0.32f, gy + 1.8f, 1.6f, Cc::rgba(255, 255, 255, held ? 72 : 125));

    if (b.code == K_BACK) {
        draw_backspace_icon(ui, b, r, bot.lighten(0.05f));
    } else {
        aino::Style ts;
        ts.font(b.font);
        ts.center();
        const bool whiteText = (b.code == K_EQ);
        const aino::Color emboss = whiteText ? Cc::rgba(150, 28, 72, 78) : Cc::rgba(255, 255, 255, 125);
        ui.draw_text(b.label, r.offset(0.0f, 0.9f), emboss, ts);
        ui.draw_text(b.label, r.offset(0.0f, -0.7f), b.pal.text, ts);
    }

    ui.pop_transform();
}

// ---------------------------------------------------------------------------
//  粒子绘制
// ---------------------------------------------------------------------------
void draw_particles(aino::Ui& ui, const AppState& app) {
    for (const Particle& p : app.particles) {
        const float lifeT = std::clamp(p.life / p.maxLife, 0.0f, 1.0f);
        const float fade = std::clamp(lifeT / 0.34f, 0.0f, 1.0f);
        const float scale = 0.58f + 0.42f * std::clamp(lifeT / 0.22f, 0.0f, 1.0f);
        const int alpha = static_cast<int>(static_cast<float>(p.color.a) * fade);
        if (alpha <= 2) continue;
        const aino::Color c = p.color.with_alpha(static_cast<uint8_t>(std::clamp(alpha, 0, 255)));

        aino::Transform t;
        t.origin = {p.x, p.y};
        t.rotate = p.rot;
        ui.push_transform(t);
        switch (p.kind) {
            case ParticleKind::Heart:
                draw_heart(ui, p.x, p.y, p.size * scale, c, false);
                break;
            case ParticleKind::Star:
                draw_sparkle(ui, p.x, p.y, p.size * scale, c, 0.0f);
                break;
            case ParticleKind::Dot:
                ui.fill_circle(p.x, p.y, p.size * 0.5f * scale, c);
                break;
            case ParticleKind::Ring:
                draw_ring(ui, p.x, p.y, p.size * scale, std::max(1.8f, p.size * 0.24f * scale), c);
                break;
        }
        ui.pop_transform();
    }
}

// ---------------------------------------------------------------------------
//  每帧主流程
// ---------------------------------------------------------------------------
void frame(aino::Ui& ui, AppState& app) {
    float dt = ui.frame_dt();
    if (!(dt > 0.0f) || dt > 0.25f) dt = 1.0f / 60.0f;
    dt = std::min(dt, 1.0f / 30.0f);

    const aino::Input& in = ui.input();

    // 桌面窗口正好 420×644（scale=1, 偏移 0）；手机 / 平板把整个场景等比缩放后居中，
    // 命中测试统一用换算回设计坐标的指针位置 (dmx, dmy)。
    const float W = ui.width(), H = ui.height();
    const float sceneS = std::min(W / 420.0f, H / 644.0f);
    const float sceneOx = (W - 420.0f * sceneS) * 0.5f;
    const float sceneOy = (H - 644.0f * sceneS) * 0.5f;
    const float dmx = (in.mouse.x - sceneOx) / sceneS;
    const float dmy = (in.mouse.y - sceneOy) / sceneS;

    // 1) 悬停区域 + 鼠标按下归属
    for (int i = 0; i < NUM_KEYS; ++i) {
        app.hover[static_cast<size_t>(i)] =
            in.pointer_hover && !in.touch_scrolling && app.buttons[static_cast<size_t>(i)].box.contains(dmx, dmy);
        if (app.hover[static_cast<size_t>(i)]) ui.set_cursor(aino::Cursor::Hand);
    }
    if (app.activeBtn < 0 && in.pressed[0]) {
        for (int i = 0; i < NUM_KEYS; ++i) {
            if (app.hover[static_cast<size_t>(i)]) {
                app.activeBtn = i;
                break;
            }
        }
    }

    // 2) 键盘映射：数字、运算符、Enter、Backspace、Esc / Delete
    auto key_press = [&](int code) {
        const int idx = find_button(app, code);
        if (idx < 0) return;
        app.buttons[static_cast<size_t>(idx)].pulse = 0.115f;
        execute_action(app, code, idx);
    };
    if (in.key_pressed[aino::KEY_ENTER]) key_press(K_EQ);
    if (in.key_pressed[aino::KEY_BACKSPACE]) key_press(K_BACK);
    if (in.key_pressed[aino::KEY_DELETE] || in.key_pressed[aino::KEY_ESC]) key_press(K_AC);
    if (!in.ctrl() && !in.alt()) {
        for (unsigned char ch : in.text_input) {
            if (ch >= '0' && ch <= '9') key_press(K_0 + (ch - '0'));
            else if (ch == '.') key_press(K_DOT);
            else if (ch == '+') key_press(K_ADD);
            else if (ch == '-') key_press(K_SUB);
            else if (ch == '*' || ch == 'x' || ch == 'X') key_press(K_MUL);
            else if (ch == '/' || ch == ':') key_press(K_DIV);
            else if (ch == '%') key_press(K_PERCENT);
            else if (ch == '=') key_press(K_EQ);
            else if (ch == 'c' || ch == 'C') key_press(K_AC);
        }
    }

    // 3) 鼠标松开：在按钮内松开才算一次点击
    int clickIdx = -1;
    if (app.activeBtn >= 0 && !in.down[0]) {
        if (app.hover[static_cast<size_t>(app.activeBtn)]) clickIdx = app.activeBtn;
        app.activeBtn = -1;
    }
    if (clickIdx >= 0) {
        Button& b = app.buttons[static_cast<size_t>(clickIdx)];
        if (!b.held) {
            // 同一帧内按下并松开（极快的点击）：补一次回弹冲量
            const float power = b.code == K_EQ ? 1.55f : (b.code == K_AC ? 1.2f : 1.0f);
            b.sy.kick(2.6f * power);
            b.sx.kick(-1.5f * power);
            b.rot.kick((static_cast<float>(clickIdx % KEY_COLS) - 1.5f) * 24.0f * power);
        }
        execute_action(app, b.code, clickIdx);
    }

    // 4) 计时器、按钮弹簧
    app.happyTimer = std::max(0.0f, app.happyTimer - dt);
    app.thinkTimer = std::max(0.0f, app.thinkTimer - dt);
    app.errorTimer = std::max(0.0f, app.errorTimer - dt);

    bool needsFrame = app.happyTimer > 0.0f || app.thinkTimer > 0.0f || app.errorTimer > 0.0f;

    for (int i = 0; i < NUM_KEYS; ++i) {
        Button& b = app.buttons[static_cast<size_t>(i)];
        const bool hover = app.hover[static_cast<size_t>(i)];

        if (b.pulse > 0.0f) {
            b.pulse = std::max(0.0f, b.pulse - dt);
            needsFrame = true;
        }
        const bool heldNow = (app.activeBtn == i && hover) || b.pulse > 0.0f;

        // 从按下回到松开：补一脚回弹，制造果冻余震
        if (b.held && !heldNow) {
            const float power = b.code == K_EQ ? 1.55f : (b.code == K_AC ? 1.2f : 1.0f);
            b.sy.kick(2.7f * power);
            b.sx.kick(-1.5f * power);
            b.rot.kick((static_cast<float>(i % KEY_COLS) - 1.5f) * 26.0f * power);
        }
        b.held = heldNow;

        const float sxT = heldNow ? 1.07f : (hover ? 1.035f : 1.0f);
        const float syT = heldNow ? 0.85f : (hover ? 1.035f : 1.0f);
        const float k = heldNow ? 560.0f : 330.0f;
        const float c = heldNow ? 24.0f : 11.5f;
        needsFrame |= b.sx.step(sxT, k, c, dt);
        needsFrame |= b.sy.step(syT, k, c, dt);

        const float tiltT = hover ? std::clamp((dmx - b.box.cx()) / b.box.w * 6.0f, -3.0f, 3.0f) : 0.0f;
        needsFrame |= b.rot.step(tiltT, 230.0f, 10.5f, dt);
        needsFrame |= b.lift.step(heldNow ? 1.0f : (hover ? -2.8f : 0.0f), 300.0f, 13.0f, dt);
    }

    // 5) 小团子、数字、显示屏、卡片的弹簧
    needsFrame |= app.mSx.step(1.0f, 250.0f, 9.0f, dt);
    needsFrame |= app.mSy.step(1.0f, 250.0f, 9.0f, dt);
    needsFrame |= app.mRot.step(0.0f, 210.0f, 10.0f, dt);
    needsFrame |= app.mHop.step(0.0f, 180.0f, 9.0f, dt);
    needsFrame |= app.resScale.step(1.0f, 280.0f, 11.5f, dt);
    needsFrame |= app.resDy.step(0.0f, 250.0f, 13.0f, dt);
    needsFrame |= app.dispScale.step(1.0f, 330.0f, 13.0f, dt);
    needsFrame |= app.dispRot.step(0.0f, 220.0f, 9.5f, dt);
    needsFrame |= app.cardRot.step(0.0f, 160.0f, 11.0f, dt);

    // 6) 粒子
    for (size_t i = 0; i < app.particles.size();) {
        Particle& p = app.particles[i];
        p.life -= dt;
        if (p.life <= 0.0f) {
            app.particles[i] = app.particles.back();
            app.particles.pop_back();
            continue;
        }
        const float drag = std::exp(-0.75f * dt);
        p.vx *= drag;
        p.vy = p.vy * drag + p.gravity * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.rot += p.vr * dt;
        ++i;
    }
    if (!app.particles.empty()) needsFrame = true;

    // 7) 眨眼调度：开心 / 出错时不眨眼；其余时间按真实时间定时唤醒
    float blink = 0.0f;
    const double now = app.now_seconds();
    if (app.happyTimer <= 0.0f && app.errorTimer <= 0.0f) {
        if (app.blinkStart < 0.0 && now >= app.nextBlink) {
            app.blinkStart = now;
            ++app.blinkCount;
        }
        if (app.blinkStart >= 0.0) {
            const double t = (now - app.blinkStart) / 0.19;
            if (t >= 1.0) {
                app.blinkStart = -1.0;
                if (app.doubleNext) {
                    app.nextBlink = now + 0.16;
                    app.doubleNext = false;
                } else {
                    float h = std::sin(static_cast<float>(app.blinkCount) * 12.9898f) * 43758.5453f;
                    h -= std::floor(h);
                    app.nextBlink = now + 2.5 + 1.0 * static_cast<double>(h);
                    app.doubleNext = (app.blinkCount % 4 == 2);
                }
            } else {
                blink = static_cast<float>(std::sin(t * 3.141592653589793));
                needsFrame = true;
            }
        } else {
            ui.request_frame_in(static_cast<float>(std::max(0.01, app.nextBlink - now)));
        }
    }
    if (needsFrame) ui.request_animation_frame();

    // 8) 绘制
    // clear() 开启 aino 的“绘制命令记录 + 前后帧比对”：没有变化的图元不会重新光栅化，
    // 只有真正变化的区域（比如被按下的那颗按钮、眨眼的团子）才会局部重绘。
    ui.clear(Cc::bgTop);

    // 画面最底层：先铺满整个窗口的渐变（桌面窗口就是 420×644，等价于只画场景）
    if (sceneS != 1.0f || sceneOx != 0.0f || sceneOy != 0.0f)
        ui.fill_rect_grad({0.0f, 0.0f, W, H}, Cc::bgTop, Cc::bgBot, 0.0f);

    aino::Transform scene;
    scene.translate = {sceneOx, sceneOy};
    scene.scale = sceneS;
    ui.push_transform(scene);

    // 场景内静态背景
    draw_background(ui);

    // 整张卡片（含屏幕和按钮）用一个弹簧做极轻微的果冻摇摆。
    // 用平移代替旋转：旋转会把卡片里所有圆角填充、文字赶到多边形 / 旋转文字慢路径上。
    aino::Transform ct;
    ct.translate = kMobileUi ? aino::Vec2{0.0f, 0.0f}
                             : aino::Vec2{app.cardRot.x * 1.8f, app.cardRot.x * 0.35f};

    ui.push_transform(ct);
    draw_card_back(ui);
    ui.pop_transform();

    // 所有柔光投影都画在屏幕空间、几何固定：阴影掩膜首帧生成一次，之后每帧命中缓存
    draw_card_shadow(ui);
    draw_display_shadow(ui);
    for (int i = 0; i < NUM_KEYS; ++i) {
        draw_button_shadow(ui, app.buttons[static_cast<size_t>(i)]);
    }

    // 实体层（屏幕、按钮各自带弹簧变换）
    ui.push_transform(ct);
    draw_display(ui, app, blink);
    for (int i = 0; i < NUM_KEYS; ++i) {
        draw_button(ui, app.buttons[static_cast<size_t>(i)], app.hover[static_cast<size_t>(i)]);
    }
    ui.pop_transform();

    draw_title(ui);
    draw_particles(ui, app);
    ui.pop_transform();
}

// ---------------------------------------------------------------------------
//  内嵌字体：把 exe 资源里的字体子集释放到 %TEMP% 缓存，再把路径交给 aino
// ---------------------------------------------------------------------------
// aino 的 font_path 只接受“字体文件路径”（内部是 AddFontResourceExW + CreateFontFileReference），
// 所以这里用 FindResourceW 从自己的 exe 里取出 RCDATA 字体，写到临时目录后再加载。
// 写一次就够：文件名带上字体字节数当版本号，之后启动发现大小一致直接复用，不再重复写盘。
#ifndef IDR_FONT
#define IDR_FONT 101   // 与 jellycalc.rc 里的资源编号保持一致
#endif

#ifdef _WIN32

std::string wide_to_utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}

// 释放内嵌字体，成功返回字体文件路径（UTF-8）；失败返回空串，由调用方走备用路径。
std::string release_embedded_font() {
    const HMODULE self = GetModuleHandleW(nullptr);   // 资源就在当前 exe 里
    // 10 = RT_RCDATA；工程没定义 UNICODE，直接用 RT_RCDATA 宏会展开成窄字符版，所以显式写宽字符
    const HRSRC res = FindResourceW(self, MAKEINTRESOURCEW(IDR_FONT), MAKEINTRESOURCEW(10));
    if (!res) return {};
    const DWORD size = SizeofResource(self, res);
    const HGLOBAL loaded = LoadResource(self, res);
    const void* bytes = loaded ? LockResource(loaded) : nullptr;   // 资源一直映射在 exe 映像里，不用释放
    if (!bytes || size == 0) return {};

    wchar_t dir[MAX_PATH + 1];
    const DWORD n = GetTempPathW(MAX_PATH, dir);
    if (n == 0 || n > MAX_PATH) return {};
    const std::wstring path = std::wstring(dir) + L"MochiCalcFont_" + std::to_wstring(size) + L".ttf";

    // 已经释放过（大小一致）就直接复用，避免每次启动都写盘
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) && info.nFileSizeLow == size)
        return wide_to_utf8(path.c_str());

    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    DWORD written = 0;
    const BOOL ok = WriteFile(file, bytes, size, &written, nullptr);
    CloseHandle(file);
    if (!ok || written != size) {   // 没写完整（比如磁盘满）就收拾干净，别留半个坏字体
        DeleteFileW(path.c_str());
        return {};
    }
    return wide_to_utf8(path.c_str());
}
#else
// 非 Windows 平台（Android）没有 exe 资源：使用系统字体（中文由系统 Noto Sans CJK 渲染）
std::string release_embedded_font() { return {}; }
#endif

}  // namespace

// 桌面与 Android 共用的启动函数：窗口由调用方给出配置
int run_app(aino::WindowConfig cfg) {
    aino::Window window(cfg);
    if (!window.ok()) return 1;
    AppState app;
    window.run([&](aino::Ui& ui) { frame(ui, app); });
    return 0;
}

#ifdef AINO_PLATFORM_ANDROID
// ---- Android（NativeActivity）：竖屏手机，触摸点击按键 ----
static void mochi_android_main(aino::detail::AndroidApp* a) {
    aino::WindowConfig cfg;
    cfg.native_surface = a->window;
    // 手机高清屏（1080×2200 物理像素）满分辨率软光栅化一帧要几十毫秒，按下去的弹簧动画会变幻灯片。
    // 改成按「逻辑尺寸 × 1.5」出图（约 590×1200 像素，和桌面 150% 缩放相当），再由系统放大：
    // 像素量降到原来的三分之一左右，按钮弹簧 / 团子表情都能跑满 60fps。
    cfg.render_density = 1.5f;
    cfg.render_max_pixels = 0.95e6f;
    cfg.ime_java_class = "dev.aino.bridge.AinoImeView";
    cfg.title = "Mochi Calc";
    cfg.anim_fps = 60.0f;
    run_app(cfg);
}
AINO_ANDROID_MAIN(mochi_android_main)
#else
int main() {
    aino::WindowConfig cfg;
    cfg.width = 420;
    cfg.height = 644;
    cfg.title = "Mochi Calc \xC2\xB7 \xE8\xBD\xAF\xE4\xB9\x8E\xE4\xB9\x8E\xE8\xAE\xA1\xE7\xAE\x97\xE5\x99\xA8";
    cfg.resizable = false;
    cfg.center = true;
    // 动画帧率封顶 60fps：高分屏 / 高刷显示器上不再按 120~144Hz 空转
    cfg.anim_fps = 60.0f;
    // 字体优先用嵌在 exe 里的那份；只有资源缺失时（例如手工编译没带 .rc）才退回 exe 旁的 assets
    std::string font = release_embedded_font();
    if (font.empty()) font = aino::executable_directory() + "assets/ZCOOLQingKeHuangYou-Regular.ttf";
    cfg.font_path = font;
    // 窗口图标（标题栏 / 任务栏 / Alt+Tab）：cfg.icon_path 留空时 aino 自动加载
    // exe 内嵌的图标资源 ID 1（见 jellycalc.rc 与 assets/app.ico），单文件即可带图标
    return run_app(cfg);
}
#endif
