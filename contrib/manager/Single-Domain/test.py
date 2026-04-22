import matplotlib.pyplot as plt
import matplotlib.font_manager as fm

# 清除matplotlib缓存
# fm._rebuild()

# 设置字体
font_path = '/usr/share/fonts/zh_CN/simhei.ttf'
font_prop = fm.FontProperties(fname=font_path)
plt.rcParams['font.family'] = font_prop.get_name()
plt.rcParams['axes.unicode_minus'] = False

# 测试绘图
plt.figure()
plt.plot([1, 2, 3], [1, 4, 9])
plt.title('中文标题测试 - 黑体/SimHei')
plt.xlabel('X轴标签')
plt.ylabel('Y轴标签')
plt.savefig('test_chinese.png')
plt.show()