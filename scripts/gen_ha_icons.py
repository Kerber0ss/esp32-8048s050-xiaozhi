"""Regenerate the HA icon previews and LVGL mapping after icon changes (Pillow)."""
import base64
import io
import json
from pathlib import Path
import re

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
FONT = ROOT / "managed_components/78__xiaozhi-fonts"
# Persistent IDs 1–95. Never derive IDs from the ordering of the vendor header.
SYMBOLS = """DEVICE_THERMOSTAT Температура
BATTERY_ANDROID_FRAME_BOLT Батарея · зарядка
BRIGHTNESS_6 Яркость
POWER_SETTINGS_NEW Питание
HOME Дом
LOCK Замок
WIFI Wi-Fi
MUSIC_NOTE Музыка
FAVORITE Сердце
SCHEDULE Часы
NOTIFICATIONS Уведомления
STAR Звезда
BATTERY_ANDROID_0 Батарея · пустая
BATTERY_ANDROID_FRAME_1 Батарея · 1 деление
BATTERY_ANDROID_FRAME_2 Батарея · 2 деления
BATTERY_ANDROID_FRAME_3 Батарея · 3 деления
BATTERY_ANDROID_FRAME_4 Батарея · 4 деления
BATTERY_ANDROID_FRAME_5 Батарея · 5 делений
BATTERY_ANDROID_FRAME_6 Батарея · 6 делений
BATTERY_ANDROID_FRAME_FULL Батарея · полная
BATTERY_ANDROID_FRAME_ALERT Батарея · тревога
SIGNAL_CELLULAR_ALT_1_BAR Сигнал · слабый
SIGNAL_CELLULAR_ALT_2_BAR Сигнал · средний
SIGNAL_CELLULAR_ALT Сигнал · сильный
ANDROID_CELL_4_BAR Сотовая сеть
ANDROID_CELL_4_BAR_OFF Нет сотовой сети
WIFI_1_BAR Wi-Fi · слабый
WIFI_2_BAR Wi-Fi · средний
WIFI_OFF Wi-Fi выключен
VOLUME_UP Громкость · выше
VOLUME_DOWN Громкость · ниже
VOLUME_MUTE Громкость · ноль
VOLUME_OFF Звук выключен
CHECK Галочка
CLOSE Закрыть
SETTINGS Настройки
DELETE Удалить
IMAGE Изображение
EDIT_SQUARE Правка
SKIP_PREVIOUS Предыдущий
SKIP_NEXT Следующий
PLAY_ARROW Воспроизведение
PAUSE Пауза
STOP Стоп
ARROW_BACK Назад
ARROW_FORWARD Вперёд
ARROW_UPWARD Вверх
ARROW_DOWNWARD Вниз
WARNING Предупреждение
LOCATION_ON Местоположение
LANGUAGE Язык
NAVIGATION Навигация
SD_CARD Карта SD
BLUETOOTH Bluetooth
CHAT_BUBBLE Сообщение
MEMORY Микросхема
PERSON Человек
ROBOT_2 Робот
DOWNLOAD Загрузка
LOCK_OPEN Открытый замок
KEY Ключ
LINK Связь
INFO Информация
HELP Справка
CHECK_CIRCLE Подтверждение
CANCEL Отмена
ALARM Будильник
PROGRESS_ACTIVITY Ожидание
HEADPHONES Наушники
MIC Микрофон
MIC_OFF Микрофон выключен
CONTACT_SUPPORT Поддержка
PHOTO_CAMERA Камера
CALENDAR_MONTH Календарь
MAIL Почта
PHONE Телефон
EXPLORE Компас
CALCULATE Калькулятор
EYEGLASSES Очки
SEARCH Поиск
SPORTS_ESPORTS Игры
WATCH Наручные часы
REPEAT Повтор
REFRESH Обновить
KEYBOARD_ARROW_LEFT Стрелка влево
KEYBOARD_ARROW_RIGHT Стрелка вправо
KEYBOARD_ARROW_UP Стрелка вверх
KEYBOARD_ARROW_DOWN Стрелка вниз
KEYBOARD_DOUBLE_ARROW_LEFT Двойная влево
KEYBOARD_DOUBLE_ARROW_RIGHT Двойная вправо
KEYBOARD_DOUBLE_ARROW_UP Двойная вверх
KEYBOARD_DOUBLE_ARROW_DOWN Двойная вниз
CLOUD_DOWNLOAD Скачать из облака
CLOUD_UPLOAD Загрузить в облако
CLOUD_OFF Облако недоступно"""


def glyphs():
    header = (FONT / 'include/material_symbols.h').read_text()
    names = {key: ord(bytes.fromhex(data.replace('\\x', '')).decode())
             for key, data in re.findall(r'#define MATERIAL_SYMBOLS_(\w+) "([^"]+)"', header)}
    src = (FONT / 'src/font_material_symbols_20_4.c').read_text()
    codes = re.findall(r'/\* U\+([A-F0-9]+) ', src)
    data = bytes(int(x, 16) for x in re.findall(
        r'0x([0-9a-fA-F]+)', src.split('glyph_bitmap[] = {')[1].split('};')[0]))
    metrics = re.findall(r'bitmap_index = (\d+), .adv_w = \d+, .box_w = (\d+), .box_h = (\d+), .ofs_x = (-?\d+), .ofs_y = (-?\d+)', src)[1:]
    assert len(codes) == len(metrics) == len(names)
    icons = {}
    for code, row in zip(codes, metrics):
        start, w, h, x, y = map(int, row)
        pixels = [(byte >> shift & 15) * 17 for byte in data[start:start+(w*h+1)//2] for shift in (4, 0)]
        icon = Image.new('L', (20, 20))
        icon.paste(Image.frombytes('L', (w, h), bytes(pixels[:w*h])), (x, 20-h-y))
        icons[int(code, 16)] = icon
    return {name: icons[code] for name, code in names.items()}


def extras():
    # Draw six additional home controls at 4x and downsample to 20 px alpha masks.
    for title in ['Лампочка', 'Лампочка включена', 'Молния', 'Розетка', 'Вода', 'Вентилятор']:
        img = Image.new('L', (80, 80))
        pen = ImageDraw.Draw(img)
        if title.startswith('Лампочка'):
            pen.ellipse((21, 12, 59, 51), fill=255 if ' ' in title else None, outline=255, width=7)
            pen.rectangle((29, 47, 51, 56), fill=255)
            pen.line((29, 61, 51, 61), 255, 5)
            pen.line((34, 69, 46, 69), 255, 5)
            if ' ' in title:
                for ray in [(5,32,14,32),(65,32,74,32),(10,6,17,13),(69,6,62,13)]:
                    pen.line(ray, 255, 6)
        elif title == 'Молния':
            pen.polygon([(47,3),(13,46),(35,46),(29,77),(67,31),(45,31)], fill=255)
        elif title == 'Розетка':
            pen.rounded_rectangle((6,6,73,73), radius=15, outline=255, width=7)
            pen.ellipse((17,17,62,62), outline=255, width=5)
            for x in [30,49]:
                pen.ellipse((x-4,36,x+4,44), fill=255)
        elif title == 'Вода':
            pen.ellipse((15,23,65,73), fill=255)
            pen.polygon([(40,3),(19,34),(61,34)], fill=255)
            pen.arc((25,32,55,62), 100, 180, fill=0, width=5)
        else:
            for _ in range(4):
                pen.ellipse((16,5,39,28), fill=255)
                pen.polygon([(18,22),(39,16),(39,35)], fill=255)
                img = img.transpose(Image.Transpose.ROTATE_90)
                pen = ImageDraw.Draw(img)
            pen.ellipse((32,32,47,47), fill=255)
        yield title, img.resize((20,20), Image.Resampling.LANCZOS)


def main():
    glyph = glyphs()
    names = dict(line.split(' ', 1) for line in SYMBOLS.splitlines())
    assert len(names) == 95 and names.keys() == glyph.keys()
    extra = list(extras())
    tiles = [glyph[name] for name in names] + [img for _, img in extra]
    atlas = Image.new('LA', (20*len(tiles), 20))
    for index, tile in enumerate(tiles):
        atlas.paste(Image.merge('LA', (Image.new('L',(20,20),255),tile)), (index*20,0))
    buf = io.BytesIO()
    atlas.save(buf, format='PNG', optimize=True)
    png = base64.b64encode(buf.getvalue()).decode()
    titles = ['Без значка', *names.values(), *(title for title, _ in extra)]
    comment = '// Generated by scripts/gen_ha_icons.py from Material Symbols (Apache-2.0) and custom icons.\n'
    web = 'const haIcons = '+json.dumps(titles,ensure_ascii=False)+';\n'
    web += "const haAtlas = 'url(data:image/png;base64,"+png+")';"
    (ROOT / 'main/panel/ha_icons.inc').write_text(comment+'R"ICONS('+web+')ICONS"\n')
    device = 'static constexpr const char* kHaGlyphs[] = {nullptr,\n'
    device += ''.join('    MATERIAL_SYMBOLS_'+name+',\n' for name in names)
    device += '};\nalignas(4) static constexpr uint8_t kHaMasks[][400] = {\n'
    for name, img in extra:
        device += '    {  // '+name+'\n'
        for y in range(20):
            device += '        '+','.join(map(str,img.tobytes()[y*20:y*20+20]))+',\n'
        device += '    },\n'
    (ROOT / 'main/home_assistant/ha_icons.inc').write_text(comment+device+'};\n')


if __name__ == '__main__':
    main()
