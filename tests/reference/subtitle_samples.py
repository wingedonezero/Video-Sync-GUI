"""Lines of dialogue in fourteen languages, and the older encodings files in
each language are found in: for the subtitle reader's reference
(gen_subtitles.py) and its encoding tests (test_subtitle_encodings.py).

The bytes of a test file are made from these lines with Python's codecs for
the Windows code pages (cp932 and the like), which is what the programs that
wrote such files used. What the reader must give back is these lines.
"""

LINES = {
    "japanese": ["こんにちは、世界。今日はいい天気ですね。", "そうですね、散歩に行きましょうか。", "①番線に電車が参ります。㈱山田商事～", "彼女は図書館で本を読んでいます。",
                 "明日の会議は午後三時からです。", "ありがとうございました。またお会いしましょう。"],
    "japanese_plain": ["こんにちは、世界。今日はいい天気ですね。", "そうですね、散歩に行きましょうか。", "一番線に電車が参ります。", "彼女は図書館で本を読んでいます。",
                       "明日の会議は午後三時からです。", "ありがとうございました。またお会いしましょう。"],
    "chinese_simplified": ["你好，世界。今天天气很好。", "我们一起去公园散步吧。", "他正在图书馆看书。", "明天的会议下午三点开始。", "非常感谢，下次再见。", "这个问题很难回答。"],
    "chinese_traditional": ["你好，世界。今天天氣很好。", "我們一起去公園散步吧。", "他正在圖書館看書。", "明天的會議下午三點開始。", "非常感謝，下次再見。", "這個問題很難回答。"],
    "korean": ["안녕하세요, 세계. 오늘 날씨가 좋네요.", "같이 공원에 산책하러 갈까요?", "그는 도서관에서 책을 읽고 있습니다.", "내일 회의는 오후 세 시에 시작합니다.",
               "정말 감사합니다. 또 만나요.", "이 질문은 대답하기 어렵습니다."],
    "russian": ["Привет, мир. Сегодня хорошая погода.", "Давай пойдём гулять в парк.", "Он читает книгу в библиотеке.", "Завтра встреча начинается в три часа дня.",
                "Большое спасибо, до встречи.", "На этот вопрос трудно ответить."],
    "french": ["Bonjour à tous, ça va très bien aujourd’hui.", "Où est-ce que tu as mis les clés ?", "Je ne sais pas, peut-être sur la table.", "Il a déjà mangé ce gâteau délicieux.",
               "Nous irons à la plage cet été.", "C’est une œuvre très célèbre — n’est-ce pas ?"],
    "german": ["Guten Tag, wie geht es Ihnen heute?", "Ich möchte ein Stück Käsekuchen, bitte.", "Die Straße ist wegen Bauarbeiten gesperrt.", "Können Sie mir bitte helfen?",
               "Das Mädchen läuft über die Brücke.", "Wir müssen früh aufstehen."],
    "polish": ["Dzień dobry, jak się pan dzisiaj czuje?", "Proszę o filiżankę herbaty z cytryną.", "Książka leży na stole obok łóżka.", "Jutro będzie padał deszcz przez cały dzień.",
               "Dziękuję bardzo, do zobaczenia później.", "Żółta gęś płynie przez rzekę."],
    "czech": ["Dobrý den, jak se dnes máte?", "Prosím šálek čaje s citrónem.", "Kniha leží na stole vedle postele.", "Zítra bude pršet po celý den.",
              "Děkuji mnohokrát, na shledanou později.", "Příliš žluťoučký kůň úpěl ďábelské ódy."],
    "greek": ["Καλημέρα, πώς είστε σήμερα;", "Θα ήθελα ένα φλιτζάνι καφέ, παρακαλώ.", "Το βιβλίο είναι πάνω στο τραπέζι.", "Αύριο θα βρέχει όλη την ημέρα.",
              "Ευχαριστώ πολύ, τα λέμε αργότερα.", "Αυτή η ερώτηση είναι δύσκολη."],
    "turkish": ["Merhaba, bugün nasılsınız?", "Bir fincan çay istiyorum, lütfen.", "Kitap masanın üstünde duruyor.", "Yarın bütün gün yağmur yağacak.",
                "Çok teşekkür ederim, görüşürüz.", "Öğrenciler sınıfta şarkı söylüyor."],
    "hebrew": ["שלום, מה שלומך היום?", "אני רוצה כוס קפה, בבקשה.", "הספר נמצא על השולחן.", "מחר ירד גשם כל היום.", "תודה רבה, נתראה אחר כך.", "השאלה הזאת קשה מאוד."],
    "arabic": ["مرحبا، كيف حالك اليوم؟", "أريد فنجان قهوة من فضلك.", "الكتاب على الطاولة.", "غدا سيهطل المطر طوال اليوم.", "شكرا جزيلا، أراك لاحقا.", "هذا السؤال صعب جدا."],
    "thai": ["สวัสดีครับ วันนี้เป็นอย่างไรบ้าง", "ขอกาแฟหนึ่งแก้วครับ", "หนังสืออยู่บนโต๊ะ", "พรุ่งนี้ฝนจะตกทั้งวัน", "ขอบคุณมากครับ แล้วพบกันใหม่", "คำถามนี้ตอบยากมาก"],
}

# language -> Python's codec for each older encoding its files are found in
CODECS = {
    "japanese": ["cp932"], "japanese_plain": ["cp932", "euc_jp", "iso2022_jp"], "chinese_simplified": ["gbk", "gb18030"], "chinese_traditional": ["cp950"],
    "korean": ["cp949"], "russian": ["cp1251", "koi8_r", "cp866", "iso8859_5"], "french": ["cp1252"], "german": ["cp1252", "iso8859_1"],
    "polish": ["cp1250", "iso8859_2"], "czech": ["cp1250", "iso8859_2"], "greek": ["cp1253", "iso8859_7"], "turkish": ["cp1254"], "hebrew": ["cp1255"],
    "arabic": ["cp1256"], "thai": ["cp874"],
}


def srt(lines: list[str]) -> str:
    return "\n".join(f"{i + 1}\n00:00:{2 * i:02d},000 --> 00:00:{2 * i + 1:02d},500\n{line}\n" for i, line in enumerate(lines))


def ass(lines: list[str]) -> str:
    events = "".join(f"Dialogue: 0,0:00:{2 * i:02d}.00,0:00:{2 * i + 1:02d}.50,Default,,0,0,0,,{line}\n" for i, line in enumerate(lines))
    return ("[Script Info]\nTitle: sample\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\n\n[V4+ Styles]\n"
            "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, "
            "ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
            "Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n\n"
            "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n" + events)
