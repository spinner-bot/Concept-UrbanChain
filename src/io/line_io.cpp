// ============================================================================
// [L1] 文件：io/line_io.cpp
// 模块：io · 文件读写
// 职责：实现线路文本格式 CUC3L 1 的解析与写出：
//       - loadLines：读取 LINE / STOPS / RUN / DWELL / HEADWAY / TRANSFER；
//       - saveLines：按线网数据写出线路与换乘记录。
// 关系：被 Editor::load / Editor::save 调用；数据对象是 core/network.h 的 Network。
//       线路里的站点以 id 存储，加载时通过 Network 已加载的 Map 换算成下标。
// 关键概念：
//   - 先解析到局部容器，校验通过后再整体替换 Network，失败不留半成品；
//   - 每条线路的站点、区间时间、停站时间、发车间隔都挂在“当前线路”上；
//   - 普通站点用 id 引用，换乘记录用线路下标与站点下标表示。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 loadLines / saveLines 的声明都在这里。
#include "io/line_io.h"

// [L4] <filesystem> 提供 std::filesystem::u8path：按 UTF-8 构造路径。
#include <filesystem>
// [L4] <fstream> 提供 std::ifstream / std::ofstream。
#include <fstream>
// [L4] <iomanip> 提供 std::setprecision / std::hex / std::setw / std::setfill。
#include <iomanip>
// [L4] <sstream> 提供 std::istringstream：逐字段解析一行。
#include <sstream>
// [L4] <string> 提供 std::string / std::to_string。
#include <string>
// [L4] <utility> 提供 std::move 等工具；本文件主要用移动语义相关支持。
#include <utility>

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] 嵌套命名空间 io：文件读写实现。
namespace io {
// [L4] 匿名命名空间：辅助函数只在当前 .cpp 内可见，
//      与 map_io.cpp 中的同名函数互不冲突。
namespace {

// [L3] trimLeft：去掉字符串开头的空格、制表符和回车符。
// 参数：text 待处理文本（只读引用）。
// 返回：去掉前导空白后的新字符串。
// 复杂度：O(字符数)。
// 调用方：loadLines 读取线路名称时使用。
// [L4] substr(begin) 复制到末尾并返回新 std::string；不改调用方字符串。
// [L5] 小结：只裁左侧空白，保留名称内部的空格。
std::string trimLeft(const std::string& text) {
    std::size_t begin = 0;
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r')) {
        ++begin;
    }
    return text.substr(begin);
}

// [L3] setError：统一的失败返回辅助函数。
// 参数：error 可空输出参数；lineNumber 出错行号；message 原因。
// 返回：固定 false，便于调用处 `return setError(...)`。
// 副作用：error 非空时写入 "line N: 原因"。
// [L4] 先判断 error != nullptr 再解引用，输出参数允许为空。
// [L5] 小结：把“写错误 + 返回失败”合成一行。
bool setError(std::string* error, std::size_t lineNumber, const std::string& message) {
    if (error != nullptr) {
        *error = "line " + std::to_string(lineNumber) + ": " + message;
    }
    return false;
}

// [L3] stripBom：去掉行首的 UTF-8 BOM。
// 参数：line 待处理行（按引用修改）。
// 副作用：可能删除行首 3 个字节。
// [L4] static_cast<unsigned char>：char 可能是有符号的，0xEF 会变成负数；
//      转成无符号后再与 0xef / 0xbb / 0xbf 比较，避免平台差异。
// [L5] 小结：只在第一行调用，防止把正文里的相同字节误删。
void stripBom(std::string& line) {
    if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xef &&
        static_cast<unsigned char>(line[1]) == 0xbb &&
        static_cast<unsigned char>(line[2]) == 0xbf) {
        line.erase(0, 3);
    }
}

}  // namespace

// [L3] loadLines：读取线路文件，构建 Network 的线路与换乘。
// 参数：path 文件路径；network 输入输出参数，其 map() 必须已加载；
//       error 可空错误输出。
// 返回：成功 true；失败 false，此时 network 不变。
// 算法：
//   1. 逐行解析，识别文件头 CUC3L 1；
//   2. LINE 开启一条新线路，后续 STOPS/RUN/DWELL/HEADWAY 作用于当前线路；
//   3. TRANSFER 收集到临时数组；
//   4. 全部读完后构建局部 Network staged，加入线路与换乘并整体校验；
//   5. 校验通过才移动赋值给 network。
// 复杂度：O(文件行数 + 站点引用数 + 线路数)。
// 调用方：Editor::load（必须在地图加载之后）。
// [L4] binary 模式 + 手动去 \r，兼容 Windows 与 Unix 换行。
// [L4] currentLine 用 -1 表示“还没有 LINE”，非换乘数据出现在它之前就是格式错误。
bool loadLines(const std::string& path, Network& network, std::string* error) {
    std::ifstream input(std::filesystem::u8path(path), std::ios::in | std::ios::binary);
    if (!input) {
        if (error != nullptr) {
            *error = "cannot open line file: " + path;
        }
        return false;
    }

    // [L4] 局部容器先承接解析结果；校验通过后才写回 network。
    DynamicArray<Line> loadedLines;
    DynamicArray<TransferRecord> loadedTransfers;
    std::string line;
    std::size_t lineNumber = 0;
    bool headerSeen = false;
    bool finished = false;
    int currentLine = -1;

    while (std::getline(input, line)) {
        ++lineNumber;
        if (lineNumber == 1) {
            stripBom(line);
        }
        // [L4] 去掉 Windows 换行残留的 \r。
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        // [L4] 空行与 # 注释行跳过。
        if (line.empty() || line[0] == '#') {
            continue;
        }

        std::istringstream stream(line);
        std::string keyword;
        stream >> keyword;

        if (!headerSeen) {
            if (keyword != "CUC3L") {
                return setError(error, lineNumber, "expected CUC3L header");
            }
            int version = 0;
            // [L4] 目前只支持版本 1；其他版本整份拒绝。
            if (!(stream >> version) || version != 1) {
                return setError(error, lineNumber, "unsupported CUC3L version");
            }
            headerSeen = true;
            continue;
        }

        if (keyword == "END") {
            finished = true;
            break;
        }

        if (keyword == "LINE") {
            std::string colorToken;
            if (!(stream >> colorToken)) {
                return setError(error, lineNumber, "LINE expects a color");
            }
            std::uint32_t color = 0;
            // [L4] try/catch：std::stoul 在字符串非法时抛异常，这里转成错误信息。
            //      base = 0 让 "0xRRGGBB" 按十六进制解析。
            try {
                color = static_cast<std::uint32_t>(std::stoul(colorToken, nullptr, 0));
            } catch (...) {
                return setError(error, lineNumber, "invalid line color: " + colorToken);
            }
            // [L4] 颜色之后整行剩余是线路名称；getline 取走后裁空白。
            std::string name;
            std::getline(stream, name);
            name = trimLeft(name);
            // [L4] 新线路先给临时 id（等于当前数组长度），addLine 时会重新分配正式 id。
            Line entry(static_cast<int>(loadedLines.size()),
                       name.empty() ? "line" : name,
                       color);
            // [L4] 移动构造入数组，避免复制线路里的动态数组。
            loadedLines.push_back(static_cast<Line&&>(entry));
            currentLine = static_cast<int>(loadedLines.size()) - 1;
            continue;
        }

        // [L4] 除 TRANSFER 外，线路相关数据必须出现在某条 LINE 之后。
        if (currentLine < 0 && keyword != "TRANSFER") {
            return setError(error, lineNumber, "line data before LINE keyword");
        }

        if (keyword == "STOPS") {
            // [L4] 按引用取出当前线路，后续直接修改它（不复制）。
            Line& target = loadedLines[static_cast<std::size_t>(currentLine)];
            std::string stationId;
            while (stream >> stationId) {
                // [L4] 文件里是站点 id，Map 里是下标；未知 id 直接报错。
                const Index station = network.map().findStation(stationId);
                if (station == kInvalidIndex) {
                    return setError(error, lineNumber, "unknown station: " + stationId);
                }
                target.stations().push_back(station);
            }
            continue;
        }

        if (keyword == "RUN") {
            Line& target = loadedLines[static_cast<std::size_t>(currentLine)];
            double seconds = 0.0;
            // [L4] 一行可包含多个区间秒数，逐个追加。
            while (stream >> seconds) {
                target.ops().segmentRunSec.push_back(seconds);
            }
            continue;
        }

        if (keyword == "DWELL") {
            Line& target = loadedLines[static_cast<std::size_t>(currentLine)];
            // [L4] 停站时间只有一个数；解析失败即报错。
            if (!(stream >> target.ops().dwellSec)) {
                return setError(error, lineNumber, "DWELL expects seconds");
            }
            continue;
        }

        if (keyword == "HEADWAY") {
            Line& target = loadedLines[static_cast<std::size_t>(currentLine)];
            HeadwayPeriod period;
            // [L4] 每个 HEADWAY 一行：起点、终点、发车间隔（秒）。
            if (!(stream >> period.startSec >> period.endSec >> period.headwaySec)) {
                return setError(error, lineNumber, "HEADWAY expects start, end, interval");
            }
            target.ops().headway.push_back(period);
            continue;
        }

        if (keyword == "TRANSFER") {
            std::string stationId;
            TransferRecord record;
            if (!(stream >> stationId >> record.fromLine >> record.toLine >> record.seconds)) {
                return setError(error, lineNumber,
                                "TRANSFER expects station, from line, to line, seconds");
            }
            // [L4] 换乘记录里的站点同样从 id 换算成下标。
            record.station = network.map().findStation(stationId);
            if (record.station == kInvalidIndex) {
                return setError(error, lineNumber, "unknown station: " + stationId);
            }
            loadedTransfers.push_back(record);
            continue;
        }

        return setError(error, lineNumber, "unknown keyword: " + keyword);
    }

    if (!headerSeen) {
        if (error != nullptr) {
            *error = "line file is empty or has no header";
        }
        return false;
    }
    if (!finished) {
        if (error != nullptr) {
            *error = "line file has no END marker";
        }
        return false;
    }

    // [L4] staged 是“候选线网”：先复制地图，再逐条加线路与换乘，
    //      全部校验通过后才替换调用方的 network。
    Network staged;
    staged.map() = network.map();
    for (std::size_t i = 0; i < loadedLines.size(); ++i) {
        // [L4] addLine 会重新分配线路 id 并接管对象；移动避免深拷贝。
        staged.addLine(static_cast<Line&&>(loadedLines[i]));
    }
    for (std::size_t i = 0; i < loadedTransfers.size(); ++i) {
        const TransferRecord& record = loadedTransfers[i];
        if (!staged.setTransferTime(record.station, record.fromLine, record.toLine,
                                    record.seconds)) {
            if (error != nullptr) {
                *error = "line " + std::to_string(i + 1) + ": invalid transfer record";
            }
            return false;
        }
    }
    // [L4] 线路顺序、站序、时间、发车间隔、换乘一起做完整校验。
    if (!staged.validate(error)) {
        return false;
    }

    // [L5] 本函数小结：解析阶段只写局部容器，校验通过后整体移动替换；
    // 失败时调用方的 network 保持原样。线路必须引用已加载地图中的站点。
    network = static_cast<Network&&>(staged);
    return true;
}

// [L3] saveLines：把 Network 的线路与换乘记录写成 CUC3L 1 文件。
// 参数：path 目标路径；network 只读数据源；error 可空错误输出。
// 返回：成功 true；打开或写入失败 false。
// 复杂度：O(线路站数 + 区间数 + 换乘数)。
// 调用方：Editor::save。
// [L4] 写线路时把站点下标换回站点 id，保证文件与地图站点顺序解耦。
bool saveLines(const std::string& path, const Network& network, std::string* error) {
    // [L4] trunc 覆盖写；binary 保证换行与编码按字节输出。
    std::ofstream output(std::filesystem::u8path(path),
                         std::ios::out | std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error != nullptr) {
            *error = "cannot open line file for writing: " + path;
        }
        return false;
    }

    output << "CUC3L 1\n";
    // [L4] 17 位有效数字保证 double 无损往返。
    output << std::setprecision(17);
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        // [L4] 只读引用，避免逐条复制线路。
        const Line& line = network.lines()[i];
        // [L4] 颜色写成 6 位十六进制：std::hex 切换进制，
        //      std::uppercase 用大写 A–F，std::setw(6)+setfill('0') 左侧补零；
        //      之后用 std::dec、std::nouppercase、setfill(' ') 恢复默认格式，避免影响后续数字。
        output << "LINE 0x" << std::hex << std::uppercase << std::setw(6) << std::setfill('0')
               << line.color() << std::dec << std::nouppercase << std::setfill(' ') << ' '
               << line.name() << '\n';
        output << "STOPS";
        for (std::size_t j = 0; j < line.stations().size(); ++j) {
            // [L4] line.stations()[j] 是 Map 下标，用 station(下标).id 换回稳定 id。
            output << ' ' << network.map().station(line.stations()[j]).id;
        }
        output << '\n';
        output << "RUN";
        for (std::size_t j = 0; j < line.ops().segmentRunSec.size(); ++j) {
            output << ' ' << line.ops().segmentRunSec[j];
        }
        output << '\n';
        output << "DWELL " << line.ops().dwellSec << '\n';
        for (std::size_t j = 0; j < line.ops().headway.size(); ++j) {
            const HeadwayPeriod& period = line.ops().headway[j];
            output << "HEADWAY " << period.startSec << ' ' << period.endSec << ' '
                   << period.headwaySec << '\n';
        }
    }

    // [L4] transferRecords() 返回一份只读快照（按值），这里用 const 局部变量承接。
    const DynamicArray<TransferRecord> transfers = network.transferRecords();
    for (std::size_t i = 0; i < transfers.size(); ++i) {
        const TransferRecord& record = transfers[i];
        output << "TRANSFER " << network.map().station(record.station).id << ' '
               << record.fromLine << ' ' << record.toLine << ' ' << record.seconds << '\n';
    }
    output << "END\n";
    // [L4] 写完后检查流状态，捕获延迟写盘错误。
    // [L5] 本函数小结：线路颜色写成 0xRRGGBB，站点用 id、换乘用线路下标；
    // 与 loadLines 的解析规则对称，保证往返读写一致。
    if (!output) {
        if (error != nullptr) {
            *error = "failed to write line file: " + path;
        }
        return false;
    }
    return true;
}

}  // namespace io
}  // namespace uc
