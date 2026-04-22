import matplotlib.font_manager as fm
import matplotlib.pyplot as plt
import matplotlib
import shutil
import os

print("=== 修复Matplotlib字体 ===")

# 清除matplotlib缓存
cache_dir = matplotlib.get_cachedir()
print(f"Matplotlib缓存目录: {cache_dir}")

if os.path.exists(cache_dir):
    try:
        shutil.rmtree(cache_dir)
        print("已清除matplotlib缓存")
    except Exception as e:
        print(f"清除缓存失败: {e}")

# 重新加载字体管理器
print("重新加载字体管理器...")
fm._load_fontmanager(try_read_cache=False)

# 检查SimHei字体
print("\n=== 查找SimHei字体 ===")
all_fonts = [f.name for f in fm.fontManager.ttflist]
print(f"总字体数量: {len(all_fonts)}")

simhei_fonts = []
for font in fm.fontManager.ttflist:
    if 'simhei' in font.name.lower():
        simhei_fonts.append(font)

if simhei_fonts:
    print(f"找到 {len(simhei_fonts)} 个SimHei字体:")
    for font in simhei_fonts:
        print(f"  - 名称: {font.name}")
        print(f"    路径: {font.fname}")
        
    # 设置全局字体
    font_name = simhei_fonts[0].name
    plt.rcParams['font.family'] = font_name
    plt.rcParams['axes.unicode_minus'] = False
    print(f"\n已设置全局字体为: {font_name}")
else:
    print("未找到SimHei字体，尝试手动添加...")
    # 手动添加字体
    font_paths = [
        '/usr/share/fonts/zh_CN/simhei.ttf',
        '/usr/share/fonts/font/simhei.ttf'
    ]
    for path in font_paths:
        if os.path.exists(path):
            try:
                fm.fontManager.addfont(path)
                print(f"手动添加字体: {path}")
            except Exception as e:
                print(f"添加字体失败 {path}: {e}")

# 重新检查
simhei_fonts = []
for font in fm.fontManager.ttflist:
    if 'simhei' in font.name.lower():
        simhei_fonts.append(font)

if simhei_fonts:
    font_name = simhei_fonts[0].name
    plt.rcParams['font.family'] = font_name
    plt.rcParams['axes.unicode_minus'] = False
    print(f"最终使用字体: {font_name}")

# 测试绘图
print("\n=== 测试中文显示 ===")
try:
    plt.figure(figsize=(10, 6))
    plt.plot([1, 2, 3], [1, 4, 9])
    plt.xlabel('X轴标签')
    plt.ylabel('Y轴标签')
    plt.title('测试中文标题 - 用户位置分布')
    plt.grid(True)
    plt.savefig('chinese_test.png', dpi=150, bbox_inches='tight')
    plt.show()
    print("测试完成！图片保存为 chinese_test.png")
except Exception as e:
    print(f"绘图测试失败: {e}")