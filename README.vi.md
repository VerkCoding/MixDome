# MixDome

[English](README.md) | Tiếng Việt

MixDome vẽ bản mix của bạn thành một sân khấu 3D trong lúc bản mix phát. Mỗi phần đứng ở chỗ bạn nghe thấy nó từ trái sang phải, cao theo chỗ bạn nghe thấy nó trên dải tần, gần theo độ to của nó trong bản mix, và rộng theo độ rộng nó nghe ra. MixDome cũng cho biết nó chắc chắn về từng phần đến đâu, và chỉ vẽ đậm một phần khi mức của phần đó trong bản mix đã biết được với sai số không quá 1 dB.

[![Cửa sổ của Stage khi một bài hát đang phát: sân khấu 3D, phần trumpet được chọn cùng chi tiết của nó, rồi góc nhìn Trên và Trước](docs/images/stage-vi.webp)](docs/images/stage-vi.mp4)

*Hai mươi giây của một bài hát trong REAPER, không có tiếng ([bản video](docs/images/stage-vi.mp4)): sân khấu 3D, phần trumpet được chọn và bảng chi tiết mở ra, rồi góc nhìn Trên và Trước. Mỗi track và mỗi return có một Node, mỗi bus có hiệu ứng có một Bus First và một Bus Last, và Stage nằm cuối cùng trên master. Các phần mang dấu ~ đi qua một bus mà lúc đó hiệu ứng của nó chưa được theo đủ sát, phần lớn là bus trống.*

Phiên bản 0.0.3 là bản beta cho Windows 64-bit. Bản này đã được thử trong REAPER 7.86 (xem [Host](#host)). Đây là phần mềm tự do, mã nguồn mở, theo giấy phép AGPL-3.0, chỉ chạy trên máy tính của bạn và không gửi gì qua mạng.

Bản tiếng Anh ([README.md](README.md)) là bản gốc; nếu hai bản khác nhau, hãy theo bản tiếng Anh.

## Mục lục

- [MixDome là gì](#mixdome-là-gì)
- [Vì sao có MixDome](#vì-sao-có-mixdome)
- [Bạn cần gì](#bạn-cần-gì)
- [Cài MixDome](#cài-mixdome)
- [Phiên làm việc đầu tiên](#phiên-làm-việc-đầu-tiên)
- [Đặt plug-in ở đâu](#đặt-plug-in-ở-đâu)
- [Đọc sân khấu](#đọc-sân-khấu)
- [Phần chắc và phần mờ](#phần-chắc-và-phần-mờ)
- [Cửa sổ](#cửa-sổ)
- [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)
- [Bus và return](#bus-và-return)
- [Dùng cho đúng](#dùng-cho-đúng)
- [Khi có gì đó trông không đúng](#khi-có-gì-đó-trông-không-đúng)
- [Giới hạn đã biết](#giới-hạn-đã-biết)
- [Host](#host)
- [Tài nguyên dùng](#tài-nguyên-dùng)
- [Quyền riêng tư](#quyền-riêng-tư)
- [Gỡ cài đặt](#gỡ-cài-đặt)
- [Cách MixDome hoạt động](#cách-mixdome-hoạt-động)
- [Miễn trừ trách nhiệm](#miễn-trừ-trách-nhiệm)
- [Hỗ trợ, góp ý và đóng góp](#hỗ-trợ-góp-ý-và-đóng-góp)
- [Giấy phép](#giấy-phép)

## MixDome là gì

MixDome gồm năm plug-in VST3 trong một tệp:

- **MixDome Node** đặt cuối cùng trên mỗi track bạn muốn có trên sân khấu. Nó đo track và cho âm thanh đi qua nguyên vẹn.
- **MixDome FX Return** đặt cuối cùng trên mỗi return hiệu ứng, như reverb hay delay. Nó là một Node được đánh dấu sẵn là return ngay từ đầu.
- **MixDome Bus First** và **MixDome Bus Last** đặt ở đầu và ở cuối mỗi bus có hiệu ứng riêng, trên cùng một kênh. Từ hai plug-in này, MixDome tính ra bus đó làm gì với từng phần đi qua nó.
- **MixDome Stage** đặt cuối cùng trên master. Nó đo bản mix, đọc mọi Node và mọi bus, rồi vẽ sân khấu trong cửa sổ của nó.

MixDome không phải là:

- **Trợ lý mix.** Nó không bảo bạn nên chỉnh gì, không chấm điểm bản mix và không nói bản mix hay hay dở. Nó cho thấy các phần đang ở đâu; làm gì với điều đó là quyết định của bạn.
- **Bộ điều khiển.** Nó không bao giờ đụng tới fader, pan, hiệu ứng hay dự án của bạn, và không bao giờ thay đổi âm thanh: mỗi plug-in của nó chép đầu vào sang đầu ra y nguyên (một bản render đã cho kết quả giống tới từng bit khi có và khi không có MixDome, trong REAPER, Cubase và Studio Pro).
- **Đồng hồ đo độ to để giao bài.** Mức của nó là mức của từng phần so với cả bản mix, không phải LUFS hay true peak.
- **Thứ thay cho việc nghe.** Nó là một góc nhìn thứ hai về những gì bạn nghe, với các giới hạn riêng (xem [Giới hạn đã biết](#giới-hạn-đã-biết)).

## Vì sao có MixDome

Một đồng hồ đo cho biết về cả bản mix, một bộ phân tích phổ cho biết về tần số. Không cái nào cho biết một phần cuối cùng nằm ở đâu trong bản mix sau mọi thứ xảy ra với nó trên đường đi: fader và pan của nó, compressor trên bus của nó, limiter trên master. Phòng nghe, tai nghe và đôi tai đã mỏi khiến điều đó khó phán đoán chỉ bằng tai.

MixDome vẽ điều đó, từng phần một, như khi nghe ở cuối chuỗi. Nó làm vậy chỉ từ âm thanh: nó không đọc routing từ DAW, nên chạy giống nhau trong mọi host nạp được plug-in VST3.

Một hình ảnh sai mà vẽ chắc nịch còn tệ hơn không có gì. Vì vậy MixDome tính xem mức của mỗi phần có thể sai tới bao nhiêu, và chỉ vẽ đậm một phần khi sai số đó không quá 1 dB. Phần nào nó chưa chắc thì được vẽ mờ, kèm một ký hiệu cho biết vì sao. Nhiều phần mờ vẫn có con số đúng; MixDome thà để mờ một phần đúng còn hơn vẽ đậm một phần sai.

## Bạn cần gì

- Windows 64-bit. Đã thử trên Windows 11; chưa thử trên Windows 10.
- Một DAW nạp được plug-in VST3.
- Microsoft Edge WebView2 cho cửa sổ của Stage. Windows 11 đã có sẵn. Nếu cửa sổ báo không khởi động được WebView2, hãy cài "WebView2 Runtime" của Microsoft (bản Evergreen, từ trang WebView2 của Microsoft) rồi mở lại cửa sổ. Các plug-in vẫn đo khi không có nó; chỉ cửa sổ cần nó.

## Cài MixDome

Bằng trình cài đặt: đóng DAW, rồi chạy `MixDome-0.0.3-setup.exe`. Trình cài cần quyền quản trị và đặt `MixDome.vst3` vào `C:\Program Files\Common Files\VST3`, thư mục mà mọi DAW đều quét. Phải đóng DAW vì Windows không cho một chương trình thay một plug-in mà chương trình khác đang nạp.

Bản beta này chưa được ký số, nên Windows có thể hiện "Windows protected your PC" khi bạn chạy trình cài. Nếu bạn tải nó từ trang GitHub của MixDome, hãy chọn *More info*, rồi *Run anyway*.

Từ tệp zip: chép thư mục `MixDome.vst3` trong tệp zip vào `C:\Program Files\Common Files\VST3`. Windows sẽ hỏi quyền quản trị.

Sau đó để DAW tìm thấy các plug-in:

- REAPER: *Options > Preferences > Plug-ins > VST*, rồi *Re-scan*.
- Cubase và Studio Pro tự tìm plug-in mới mỗi lần khởi động.

Cả năm plug-in nằm dưới tên VerkCoding, trong nhóm analyzer.

## Phiên làm việc đầu tiên

1. Đặt MixDome Node trên mọi track bạn muốn có trên sân khấu, cuối cùng trong các hiệu ứng của track. Trên track có hơn hai kênh, nó đo hai kênh đầu.
2. Đặt MixDome FX Return cuối cùng trên mỗi return hiệu ứng, như reverb hay delay (xem [Bus và return](#bus-và-return)).
3. Trên mỗi bus hay folder có hiệu ứng riêng, như bus trống có compressor hay bus premaster, đặt MixDome Bus First đầu tiên trong các hiệu ứng và MixDome Bus Last cuối cùng, sau mọi hiệu ứng khác. Bus không có hiệu ứng thì không cần cả hai.
4. Đặt MixDome Stage cuối cùng trên track master (trong một số DAW gọi là kênh output hay Main), sau compressor, limiter hay chuỗi mastering của nó. Nếu master có hiệu ứng, đặt thêm một Bus First đầu tiên trên master. Plug-in reference hay chỉnh phòng đặt sau Stage.
5. Mở cửa sổ của Stage và phát.

Mỗi phần xuất hiện ngay khi được nghe thấy. Trong giây đầu tiên nó được vẽ như khi nghe trên track riêng, đánh dấu ○ (riêng). Trong mấy giây tiếp theo nó được vẽ mờ và đánh dấu … (đang đo) trong lúc MixDome theo âm thanh của nó tới Stage, mất khoảng 10 giây sau khi mở cửa sổ. Sau đó nó được vẽ đậm khi mức của nó đã chắc, nếu không thì vẽ mờ, kèm một ký hiệu và chi tiết cho biết lý do.

Dòng cách đặt ở đầu bảng bên trái cho biết phiên đang ra sao, ví dụ "6/6 bus đủ hai đầu · 9/12 phần chắc chắn". Nếu một bus thiếu một trong hai đầu, dòng dưới thanh trên cùng nêu tên bus đó và cho biết cần đặt gì ở đâu.

Các dự án dựng cho 0.0.2, chỉ có Node và Stage đầu tiên trên master, vẫn chạy như trước (xem [Chỉ có Node](#chỉ-có-node)).

## Đặt plug-in ở đâu

MixDome tính ra mỗi phần đứng ở đâu từ chính âm thanh, bằng cách so những gì mỗi Node, mỗi bus và master nghe thấy. Nó không đọc routing từ DAW, nên nó cần nghe thấy mọi nguồn âm thanh trong bản mix.

| Trong phiên của bạn | Đặt ở đó |
|---|---|
| Mỗi track có phát | Một Node, cuối cùng trong các hiệu ứng của track |
| Mỗi return hiệu ứng (reverb, delay) | Một FX Return, cuối cùng trên return |
| Một bus hay folder có hiệu ứng riêng | Một Bus First, đầu tiên trong các hiệu ứng, và một Bus Last, cuối cùng, trên cùng một kênh |
| Một bus hay folder không có hiệu ứng | Không cần gì |
| Master | Stage, cuối cùng trong các hiệu ứng, và một Bus First đầu tiên nếu master có hiệu ứng |

Trên một track, Node nghe mọi thứ các hiệu ứng của track làm, kể cả compressor, nên hãy đặt nó sau tất cả.

Khi một bus có Bus First và Bus Last, MixDome tìm ra những phần nào đi vào bus, cùng fader và pan của chúng, và tính ra các hiệu ứng của bus làm gì với từng phần: EQ, compressor, limiter, saturation, theo từng lúc chúng thay đổi. Với master cũng vậy, từ Bus First của nó tới Stage. Fader và pan trên đường đi, và bus nằm trong bus, cũng được theo. Meter đặt sau Stage không ảnh hưởng gì.

Những gì nó không theo đủ sát thì để mờ các phần liên quan, với lý do trong chi tiết của chúng: hiệu ứng thêm nhiều âm thanh của riêng nó, như reverb hay widener trên bus, hoặc thay đổi nhanh hơn mức nó theo được, như compressor đa dải làm việc mạnh. Độ trễ trôi theo thời gian (wow và flutter của tape, độ trôi) được đọc ra và gỡ đi, còn bộ lọc trôi (phaser, auto-filter) được bám theo, để các phần sau chúng có thể chắc chắn; chỗ nào cái trôi vẫn để lại nhiều, bus được gọi đúng tên như vậy. Chorus thêm âm thanh của riêng nó nên các phần sau nó vẫn mờ. Một phần mà âm thanh tới bản mix bằng hai đường cùng lúc, như một send trước fader tới một bus song song, cũng bị vẽ mờ.

### Chỉ có Node

Khi không có Bus First hay Bus Last nào, MixDome so các phần với bản mix mà Stage nghe, như 0.0.2. Khi đó hãy đặt Stage đầu tiên trên master, trước compressor, limiter hay tape, và thêm một Node cuối cùng trên master, sau tất cả, đặt là *After master*. MixDome sẽ đưa mỗi phần qua những gì khâu xử lý của master làm với bản mix, và thanh trên cùng ghi "Khi nghe, sau xử lý master". Sân khấu hiện trễ một chút, bằng độ trễ của khâu xử lý (khoảng một phần ba giây trong REAPER, sau một chuỗi mastering có độ trễ khoảng 0,16 giây). Khi MixDome thấy một Node chứa cả bản mix, nó tự hỏi bạn, với các nút *After master*, *Bus* và *Đây là một phần*; cho tới khi bạn trả lời, Node đó được để ngoài phép phân tích.

Giữa các Node và Stage, nó theo được fader và pan, núm độ rộng, đảo pha, xử lý mid/side, widener, EQ và các bus chỉ cộng tín hiệu. Khâu xử lý làm mức thay đổi theo thời gian ở đó, như compressor trên một bus, để mờ các phần bị nó đổi mức, và chỉ những phần đó. Khi đó một Node trên bus phải được đánh dấu là bus (xem [Bus](#bus)).

## Đọc sân khấu

| Bạn thấy gì | Nghĩa là gì |
|---|---|
| Trái hay phải | Nơi bạn nghe thấy phần đó. Hai loa đứng ở 30° mỗi bên. |
| Thấp hay cao | Nơi bạn nghe thấy phần đó trên dải tần, từ 20 Hz ở sàn tới 20 kHz ở đỉnh (xem [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)). Độ cao đi theo thang của chính các bộ lọc trong tai (thang ERB), nên phần giữa dải tần, nơi phần lớn bản mix được nghe thấy, chiếm phần lớn bức tường. Thang ở mép trái sân khấu đọc độ cao tại khoảng cách của hai loa. |
| Tai bạn và dải sáng | Tai bạn và tweeter của hai loa ở 2 kHz. Dải sáng trên tường và sàn, từ 1 đến 3,5 kHz, là nơi tai chú ý nhất: giọng hát, tiếng bật đầu của hầu hết nhạc cụ, và chỗ bắt đầu vùng tai nhạy nhất. |
| Gần và to, hay xa và nhỏ | Mức của phần đó trong bản mix, so với cả bản mix. Các vòng trên sàn đánh dấu 0, -10, -20 và -30 dB. Phần nhỏ hơn cũng được vẽ mờ hơn. Đây là mức, không phải khoảng cách: một phần nhỏ được vẽ ở xa phía sau dù nó nghe ra sao. |
| Kéo dãn ngang | Một phần rộng: kênh trái và kênh phải của nó ít điểm chung. Một phần mono thì tròn. |
| Chỉ có viền | Một bus hoặc một return. |
| Mờ, có ký hiệu | Chưa chắc, hoặc còn đang đo. Ký hiệu cho biết thuộc loại lý do nào (xem [Phần chắc và phần mờ](#phần-chắc-và-phần-mờ)). |
| Một vệt trên sàn | Chỗ phần đó đứng, với một đường thẳng lên tới nó, để đọc được trái, phải và mức từ mọi góc nhìn. |
| Một thanh đứng mảnh | Ở chế độ Thính giác, trên phần đang chọn hoặc đang được trỏ chuột: từ chỗ một phần tư độ to của nó nằm dưới tới chỗ ba phần tư nằm dưới. |

Nhãn của mỗi phần chỉ mang tên của nó, thêm một ký hiệu phía trước khi có điều cần nói. Chú giải, ở cuối bảng bên phải, giải thích mọi ký hiệu.

Mỗi phần được vẽ ở chỗ bản mix đặt nó: sau fader, pan và độ rộng của nó, các bus nó đi qua và các hiệu ứng trên đường đi. Cho tới khi MixDome nghe được khoảng một giây của một phần, nó vẽ phần đó như khi nghe trên track riêng, trước fader và pan. Một phần im lặng sẽ lùi ra sau và mờ dần.

## Phần chắc và phần mờ

Mỗi phần được xét riêng: điều làm một phần đáng ngờ không ảnh hưởng tới các phần khác.

Khi phiên có Bus First và Bus Last, một phần là chắc chắn khi mức của nó trong bản mix được tính ra từ âm thanh, sai không quá 1 dB: nó đã được theo tới Stage trong vài giây, mỗi bus trên đường đi của nó cộng lại khớp ở đầu bus, và những gì hiệu ứng của mỗi bus đó làm với nó được theo đủ sát ở cuối bus.

Khi chỉ có Node, một phần là chắc chắn khi tất cả các điều sau đều đúng: MixDome đã có nó ít nhất 4 giây và mức của nó giữ trong khoảng 0,5 dB suốt 2 giây gần nhất; mức của nó có thể sai tới không quá 0,6 dB và không nhảy từ lúc này sang lúc khác; và các Node giải thích được từ 99,5 % bản mix trở lên ở chỗ nó vang lên.

Một phần vừa trở nên chắc chắn chỉ được vẽ đậm sau khi nó giữ chắc chắn liền 2 giây, để nó không nhấp nháy; nó mờ đi ngay khi không còn chắc.

Một phần mờ mang một ký hiệu cho loại lý do. Chi tiết của nó nêu chính lý do, mỗi lý do một dòng:

| Ký hiệu | Loại | Lý do |
|---|---|---|
| ! | Cách đặt | Nó đi qua một bus có Bus First mà chưa có Bus Last. Một bus, hoặc master, nghe thấy âm thanh mà các phần của nó cộng lại không ra (một track không có Node, hoặc master có hiệu ứng trước Stage mà chưa có Bus First). Âm thanh của nó không có trong bus nào, cũng không có tại Stage (nó đi ra một ngõ khác, hoặc đi qua một kênh có hiệu ứng mà chưa có Bus First và Bus Last). Nó đi vào nhiều bus cùng lúc, như khi có send trước fader. Khi chỉ có Node: phần lớn bản mix không đến từ Node nào. |
| ~ | Hiệu ứng | Lúc này chưa theo đủ sát những gì hiệu ứng của một bus trên đường đi làm với nó (chúng thêm âm thanh của riêng chúng, thay đổi nhanh, hoặc làm âm thanh trôi theo thời gian nhanh và sâu hơn mức theo được). Một bus trên đường đi làm âm thanh trôi theo thời gian hoặc quét bộ lọc. Khi chỉ có Node: khâu xử lý sau các Node đổi mức của nó theo cách Stage không theo được. |
| … | Đang đo | MixDome còn đang theo nó tới Stage hoặc đang chốt nó, nó mới chắc chắn chưa tới 2 giây, hoặc không kịp tính phần này (máy đang bận, hoặc phiên rất lớn). |
| ≈ | Chồng lấn | Bản mix chưa cho tách đủ rõ mức của nó khỏi các phần khác: có phần nghe gần như giống hệt, như một bản double hay một micro thứ hai trên cùng nhạc cụ, hoặc nó nằm thấp hơn chúng nhiều. Khi chỉ có Node: các Node giải thích được dưới 99,5 % bản mix ở chỗ nó vang lên. |

Các ký hiệu cho biết một phần là gì, chứ không phải vì sao nó mờ:

| Ký hiệu | Nghĩa là |
|---|---|
| ○ | Riêng: được vẽ như khi nghe trên track riêng, chưa tính ra từ bản mix. |
| ▢ | Một bus, hoặc cả một bus được vẽ thành một hình. |
| ↩ | Một return. |
| ? | MixDome hỏi nó là gì: bấm vào nó. |
| · | Đang im lặng. |
| ± | Ngược pha: kênh trái và phải của nó triệt nhau khi nghe mono. |

Các con số của một phần mờ vẫn có trong chi tiết của nó, in nghiêng: hãy đọc chúng như một gợi ý, không phải một phép đo.

"Chắc chắn" chắc đến đâu, đo trên các bản mix dựng sẵn mà mức thật của từng phần được biết suốt tới đầu ra (mỗi track một Node, âm thanh được đưa vào theo từng khối như một host, không biết gì trước, mỗi phần một số đọc mỗi giây):

- Có Bus First và Bus Last trên mỗi bus có hiệu ứng, trên 46 bản mix của ba bài: không số đọc nào được vẽ là chắc chắn sai quá 1 dB (xa nhất 0,94 dB). Khi phiên được dựng như trên, 84 % số đọc là chắc chắn, 97 % nếu tính theo độ to. Có widener trên hai bus: 77 %; có compressor đa dải trên mọi bus: 66 %; có reverb trên hai bus: 36 %.
- Trên 123 lần chạy có tape, phaser, chorus, bộ lọc trôi, clipper và saturator, trên master hoặc trên bus: không số đọc nào được vẽ là chắc chắn sai quá 1 dB.
- Trong REAPER 7.86 với hiệu ứng thật trên bus và trên master (phaser, chorus và bộ lọc quét của REAPER, và tape Abbey Road J37 với wow và flutter của nó), đối chiếu với bản render của từng phần riêng: không số đọc nào được vẽ là chắc chắn sai quá 1 dB.
- Chỉ có Node, trên 223 bản mix với 31 kiểu xử lý: 99,95 % số đọc được vẽ là chắc chắn sai không quá 1 dB, 97,9 % ở bản mix tệ nhất; 27 % số đọc là chắc chắn.

Đây là các bản mix dựng sẵn và một host thật. Hiệu ứng khác và phiên khác có thể cho kết quả tệ hơn; nếu bạn gặp, mong bạn báo lại (xem [Hỗ trợ, góp ý và đóng góp](#hỗ-trợ-góp-ý-và-đóng-góp)).

## Cửa sổ

Cửa sổ có một thanh trên cùng, sân khấu ở giữa, và hai bảng: *Phần và bus* bên trái, *Chi tiết* bên phải. Mỗi bảng ẩn được riêng, bằng mũi tên ở đầu bảng hoặc nút của nó trên thanh trên cùng, thành một thanh mảnh ở mép cửa sổ; bấm vào thanh mảnh đó để mở lại. Các bảng giữ trạng thái trên máy tính này. Lần đầu dùng, bảng bên phải ẩn trong cửa sổ hẹp hơn 1280 pixel, như cửa sổ plug-in lúc mới mở (960 x 620). Không có gì tự mở hay tự đóng một bảng: khi bảng chi tiết đang ẩn, thanh mảnh của nó hiện một chấm trong lúc có một phần đang được chọn.

### Thanh trên cùng

Từ trái sang phải: trạng thái, điểm mà sân khấu được đo, sân khấu chắc đến đâu, rồi tới các nút. Mỗi mục có chỗ riêng, nên không gì trên thanh xê dịch trong lúc nhạc phát.

- Trạng thái đếm các phần, ví dụ "Nghe thấy 12 phần, 1 không vẽ": các phần đang nghe thấy, và bao nhiêu phần không được vẽ vì nằm thấp hơn phần to nhất quá mức *Ẩn dưới*. Nó cũng có thể ghi "Đang chờ Stage…" (không có MixDome Stage nào chạy trong phiên này), "Chưa có Node nào", "Lúc này không nghe thấy gì", hoặc "Host đang render" (sân khấu trống trong lúc DAW render, và trở lại khi DAW phát tiếp).
- Điểm đo cho biết các con số được đo ở đâu:

  | Thanh trên cùng ghi | Nghĩa là |
  |---|---|
  | Như khi nghe tại Stage | Phiên có Bus First hoặc Bus Last: mỗi phần như trong bản mix tại chỗ đặt Stage, sau các bus và các hiệu ứng của master đứng trước Stage. Hiện khoảng 1,5 giây sau khi bạn nghe; chú thích khi trỏ chuột cho biết trễ bao nhiêu. |
  | Khi nghe, sau xử lý master | Chỉ có Node, với một Node After master. Chú thích cho biết khâu xử lý thêm vào bao nhiêu âm thanh không phải của các phần, như saturation và tiếng ồn. |
  | Trước xử lý master | Chỉ có Node, không có Node After master. Sân khấu đúng cho bản mix trước xử lý master, mà bản mix đó có thể nghe khác. |
  | Sau khâu xử lý Stage không theo được | Chỉ có Node: Stage phát hiện compressor, limiter hay tape sau các Node. Các phần bị nó đổi mức được vẽ mờ. |

- Độ chắc: khi có Bus First và Bus Last, "9/12 phần chắc chắn", số phần đang nghe được vẽ là chắc chắn. Khi chỉ có Node, "Node giải thích được 97 %", phần công suất của bản mix mà các phần có Node giải thích được; phần còn lại là âm thanh không thuộc Node nào (một track hay return không có Node, tiếng ồn, một hiệu ứng có điều biến). Nó chuyển sang vàng hổ phách dưới 85 % và sang đỏ dưới 60 %, và ghi "đang đo" khi phần lớn các phần còn đang đo.
- *Tín hiệu* và *Thính giác* chọn độ cao mang nghĩa gì.
- *3D*, *Trên* và *Trước* đổi góc nhìn. Kéo chuột trên sân khấu để xoay, và dùng con lăn chuột để lại gần hay ra xa.
- *Cài đặt*, *Phần* (bảng bên trái), *Chi tiết* (bảng bên phải) và *Giới thiệu*. Trong cửa sổ hẹp hơn 1280 pixel chúng chỉ hiện biểu tượng; hẹp hơn 760 pixel, trạng thái, điểm đo và độ chắc xuống hàng thứ hai, ở dạng rút gọn. Chú thích khi trỏ chuột luôn cho đủ nội dung.

Một dòng dưới thanh trên cùng cho các con số của chính bản mix, ví dụ "Bản mix: ở giữa, rộng 23 %, tâm nghe 1,26 kHz". Một thông báo dùng chính dòng đó, có dấu "!", với câu đầu tiên của nó: những gì còn thiếu ở một bus, theo tên của nó ("Drums chưa có Bus Last", "Drums chưa có Bus First", "Không tìm thấy Drums tại Stage", "Drums có nhiều hơn các phần của nó cộng lại", "Drums làm âm thanh trôi theo thời gian"), hoặc khi chỉ có Node, khâu xử lý Stage không theo được, phần lớn bản mix không đến từ Node nào, hay "Các Node chỉ giải thích được 52 % bản mix". *Xem thêm* mở toàn bộ thông báo cùng việc cần làm, còn *Ẩn* đóng nó cho tới khi nguyên nhân quay lại. Khi DAW phát nhanh hơn hay chậm hơn bình thường, dòng này báo như vậy: không căn được bản mix với các track, và mọi phần được cho thấy như khi nghe trên track riêng.

### Phần và bus (bảng bên trái)

Ở đầu bảng là dòng cách đặt: bao nhiêu bus đủ hai đầu, và bao nhiêu phần đang nghe là chắc chắn.

Danh sách cho thấy mọi phần. *Thứ tự* chọn cách xếp:

- *Cây bus* (mặc định): như âm thanh đi tới bản mix, từ master trở xuống, mỗi bus cùng những gì đi vào nó, các hàng của mỗi bus theo thứ tự track trong DAW, nên một hàng không bao giờ nhảy chỗ. Các phần sau xử lý master nằm sau, dưới mục riêng. Một phần chưa biết thuộc bus nào thì nằm ở cấp trên cùng.
- *Gần nhất*: theo mức trong bản mix, như trên sân khấu, xếp lại nhiều nhất một lần mỗi giây và đứng yên khi chuột ở trên danh sách. Bus, các phần không vẽ, các phần im lặng, các phần chưa nghe thấy và các phần bạn đã ẩn nằm sau, dưới mục riêng.

Mỗi hàng có, từ trái sang phải:

- **Theo dõi** (con mắt): vẽ phần đó trên sân khấu hay không. Con mắt của một bus đặt cho mọi phần nó mang. Lựa chọn này được lưu cùng dự án, như *Ẩn*, và phép phân tích vẫn chạy dù bạn chọn gì: một phần bạn không vẽ vẫn được tính trong bản mix và vẫn ảnh hưởng tới việc các phần khác có chắc hay không.
- **Chỉ xem** (nút tròn): chỉ vẽ các hàng được chọn xem; chỉ xem một bus thì vẽ bus đó và mọi thứ đi qua nó. Lựa chọn này kéo dài khi cửa sổ còn mở. Nút chỉ xem ở hàng bản mix bỏ mọi chỉ xem.
- Tên của phần theo màu của nó, ký hiệu của nó, và mức của nó trong bản mix tính bằng dB, với một thanh từ -40 tới 0 dB. Hàng của một bus có một nút vẽ cả bus thành một hình thay cho các phần của nó, và ngược lại; lựa chọn đó được lưu cùng dự án, trong Bus Last của bus.

Hàng đầu tiên là cả bản mix, để so sánh. Bấm vào một hàng để chọn phần đó; bấm đúp vào một tên để đổi tên.

Dưới danh sách là những gì sân khấu vẽ, tất cả chỉ đổi cách nhìn:

- *Tô màu*: *Riêng*, mỗi phần theo màu riêng của nó; *Bus*, theo màu của bus nó đi vào (đi thẳng vào master thì màu xám); *Chắc*, phần chắc chắn một màu, phần mờ một màu khác, phần đang đo màu xám; *Lý do*, phần mờ theo màu lý do của nó, như ký hiệu và chú giải.
- *Nhãn*: *Tất cả* các tên; *Phần to*, tên các phần trong khoảng 12 dB so với phần to nhất; *Đang chọn*, tên phần đang chọn và phần đang trỏ chuột. Các phần khác chỉ giữ ký hiệu.
- *Hiện*: *Tất cả* các phần đang nghe, hoặc *Chỉ phần chắc*. Các phần còn lại vẫn được phân tích và có trong danh sách.
- *Giữ hình*: giữ hình đứng yên trong khi phép phân tích vẫn chạy; hình bắt kịp khi bạn thả ra.
- *Chụp A*: giữ vị trí hiện tại của mọi phần. *So sánh* khi đó vẽ A cạnh các phần như hiện tại: một đường viền ở chỗ mỗi phần từng đứng, và một đường nối tới chỗ nó đang đứng. Chi tiết của một phần thêm vào nó đã dịch bao xa so với A, theo độ, dB và độ cao. Rất tiện trước và sau một thay đổi: một fader, một EQ, một compressor.

Tô màu, Nhãn và Hiện được giữ trên máy tính này; Giữ hình, Chụp A và So sánh kéo dài khi cửa sổ còn mở.

### Chi tiết (bảng bên phải)

Ở đầu bảng, với phần đang chọn:

- tên của nó (để trống thì nó lấy tên track như DAW đặt);
- màu của nó, bằng nút tròn, hoặc *track* để lấy màu của track;
- nó là gì: *Phần*, *Bus*, *Return* hay *After master*;
- *Ẩn*, thôi vẽ nó, giống như con mắt của nó trong danh sách.

Các nút này vẫn nằm nguyên chỗ, ở dạng mờ, khi chưa chọn phần nào.

Tiếp theo là các con số của phần đang được trỏ chuột, hoặc của phần đang chọn, luôn ở cùng chỗ. Khi chưa chọn phần nào, chính các ô đó cho các con số của bản mix.

| Ô | Cho biết gì |
|---|---|
| Nghe ở | Trái hay phải, tính bằng độ so với chính giữa. |
| Độ rộng | 0 % là một điểm, 100 % là từ loa này sang loa kia. |
| Mức | Phần đó so với cả bản mix, tính bằng dB. |
| Tâm nghe | Nơi tai nghe thấy nó: độ cao ở chế độ Thính giác. |
| Tâm phổ | Nơi công suất của nó nằm: độ cao ở chế độ Tín hiệu. |
| Độ to | Tính bằng sone: 2 sone nghe to gấp đôi 1 sone. |
| Nghe tách | Mức của nó cao hơn bao nhiêu so với điểm mà người nghe trung bình không còn nhận ra nó trong bản mix (xem [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)). |
| Độ tin cậy | Mức của nó trong bản mix có thể sai tới bao nhiêu, tính bằng dB, theo những gì MixDome đọc được từ âm thanh. |
| Giải thích được | Khi chỉ có Node, các Node giải thích được bao nhiêu phần bản mix ở chỗ phần này vang lên. |

Ô nào MixDome chưa có số thì ghi "-". Dưới các ô là độ to của phần đó theo từng dải quãng tám, cùng những gì che nó. Dưới nữa, trong một khung cuộn được: các lý do nó mờ, nó có được nghe tách ra không và những phần che nó nhiều nhất, *Chung âm thanh với* một phần khác khi hai phần nghe gần như giống hệt (mức của hai phần cộng lại là chắc, cách chia giữa chúng thì kém chắc hơn), nửa giữa độ to của nó nằm ở đâu, và các con số của nó được đo ở đâu, hiện trễ bao nhiêu.

Ở cuối bảng là chú giải: các hình, độ cao, dải sáng và mọi ký hiệu nghĩa là gì. Bấm vào tiêu đề của nó để thu gọn.

### Cài đặt và Giới thiệu

*Cài đặt* có năm lựa chọn, giữ trên máy tính này:

- *Độ bám*: tốc độ các phần bám theo nhạc. Vừa đặt mỗi phần theo nửa giây gần nhất của nó (trái hay phải, và độ rộng) và một giây gần nhất (độ cao và mức). Nhanh dùng một nửa các thời gian đó, Chậm dùng gấp đôi.
- *Mức nghe*: bạn nghe to đến đâu, cho Thính giác. *Vừa* nghĩa là pink noise ở -20 dBFS trong một kênh phát ra 83 dB SPL từ loa của nó (một mức hiệu chuẩn phòng thu thường dùng); *Nhỏ* thấp hơn 10 dB và *To* cao hơn 10 dB.
- *Ẩn dưới*: các phần thấp hơn phần to nhất quá số dB này không được vẽ, để tiếng ồn nền và tiếng lọt micro không làm rối sân khấu. Từ 20 đến 60 dB; mặc định 40 dB.
- *Giao diện*: *Tối* (mặc định), *Sáng*, *Thuần Đen*, *Thuần Trắng*, hoặc *Windows*, theo thiết lập tối hay sáng mà Windows đặt cho ứng dụng.
- *Ngôn ngữ*: *English* (tiếng Anh), *Tiếng Việt*, hoặc *Windows* (mặc định), theo ngôn ngữ hiển thị của Windows. Trong tiếng Việt, số dùng dấu phẩy thập phân, như 1,38 kHz.

*Giới thiệu* cho một bản tóm tắt của trang này. *Hiện chi tiết phân tích*, ở cuối, thêm một dòng dưới thanh trên cùng với các con số của chính phép phân tích, để gửi kèm báo lỗi.

Bốn giao diện, ở cùng một khoảnh khắc của cùng một bài hát:

| Tối | Sáng |
|---|---|
| ![Cửa sổ của Stage với giao diện Tối](docs/images/stage-dark-vi.png) | ![Cửa sổ của Stage với giao diện Sáng](docs/images/stage-light-vi.png) |
| **Thuần Đen** | **Thuần Trắng** |
| ![Cửa sổ của Stage với giao diện Thuần Đen](docs/images/stage-black-vi.png) | ![Cửa sổ của Stage với giao diện Thuần Trắng](docs/images/stage-white-vi.png) |

Mỗi phần bắt đầu với tên và màu của track như DAW đặt. Những gì bạn tự đặt cho một phần (tên, màu, vai trò, có vẽ hay không) được lưu cùng dự án, trong MixDome Node của phần đó, và trở lại khi bạn mở lại dự án. Lệnh undo của DAW không hoàn tác những thiết lập này.

## Thính giác và Tín hiệu

Hai nút trên thanh trên cùng chọn độ cao mang nghĩa gì:

- *Thính giác* (mặc định) đặt một phần ở nơi tai bạn thấy độ to của nó: tâm độ to của nó ở mức của nó trong bản mix, sau độ nhạy của tai với từng tần số ở mức bạn nghe. Một tiếng kick được nghe ở gần 1 kHz, từ tiếng click của nó, dù phần lớn công suất nằm ở tiếng thump.
- *Tín hiệu* đặt một phần ở nơi công suất của nó nằm: tâm phổ của nó. Cũng tiếng kick đó nằm ở gần 40 Hz.

Cả hai được vẽ trên cùng thang ERB, và chi tiết của một phần cho cả hai.

Thính giác giả định bạn nghe bằng loa đặt trước mặt, ở mức đặt trong *Cài đặt > Mức nghe*. Nó dùng một mô hình độ to chuẩn (của Moore và Glasberg, mô hình đứng sau ISO 532-2). Độ cao là độ to của mỗi phần như thể không có gì khác đang phát: trong một bản mix đầy đủ, mô hình sẽ nghe gần như mọi phần đều bị phần còn lại che, điều không khớp với những gì người nghe kể lại. Khi có Bus First và Bus Last, hoặc một Node After master, nó nghe mỗi phần như khi ra khỏi khâu xử lý của master; khi chỉ có Node mà không có Node After master, nó nghe ở mức của phần đó tại Stage, trước khâu xử lý ấy.

Thay vào đó, những gì che một phần được cho thấy trong chi tiết của nó:

- Dưới mỗi dải quãng tám, phần đó cao hơn (+) hay thấp hơn (-) bao nhiêu so với ngưỡng mà phần còn lại của bản mix đặt ra ở đó (hiện tượng che theo Moore, Glasberg và Baer). Dải được vẽ theo màu của phần khi nó cao hơn từ 3 dB trở lên, nhạt hơn khi ở trong khoảng 3 dB, và màu xám khi thấp hơn.
- *Nghe tách*: mức của phần đó cao hơn (+) hay thấp hơn (-) bao nhiêu so với điểm mà người nghe trung bình không còn nhận ra nó trong bản mix, lấy từ một bài kiểm tra nghe đã công bố với 656 người nghe (Hake và cộng sự, 2023). Ở 0 dB, người nghe trung bình vừa đủ nhận ra nó. Mỗi người lệch khỏi mức trung bình vài dB về hai phía, và một phần dưới 0 dB vẫn có thể được nghe như một phần của âm thanh bản mix.
- *Bị che nhiều nhất bởi*: các phần che nó nhiều nhất, cùng tỷ lệ của chúng. Những gì đi cùng phần đó trong bản mix (các micro khác của nó, các bản double của nó, các bus nó đi qua) được nghe cùng với nó và không bao giờ tính là che nó. Một phần có một phần là cùng âm thanh được đánh dấu "(một phần là cùng âm thanh)", và chỉ phần âm thanh còn lại được tính.

Các giá trị này cần khoảng một giây âm thanh của phần đó để tính, và chúng đi theo nhạc: một phần phát từng đợt được xét ở các đợt đó.

## Bus và return

### Bus

Đặt một Bus First ở đầu và một Bus Last ở cuối mỗi bus có hiệu ứng riêng. Hai plug-in được ghép theo kênh của chúng: tên và số thứ tự của kênh, trong chừng mực DAW cho biết. Một bus chỉ có một trong hai sẽ được nêu tên ở dòng dưới thanh trên cùng. Có Bus First mà chưa có Bus Last thì các phần đi qua bus bị vẽ mờ (!); có Bus Last mà chưa có Bus First thì cả bus được vẽ thành một hình, vì không biết gì về các phần của nó. Nếu hiệu ứng của bus làm âm thanh của nó thay đổi, bus chứa nó cũng không cộng lại khớp, và các phần đi qua bus đó cũng bị vẽ mờ. Một Bus First hay Bus Last mà DAW không gọi (chẳng hạn khi bị bypass trong REAPER) được tính là thiếu cho tới khi nó được gọi lại, và vài giây sau đó các phần của bus được tính lại. Bypass cả chuỗi hiệu ứng trên kênh của một bus thì bus đó không còn hiệu ứng riêng, nên không cần cả hai.

Khi đã có Bus First và Bus Last thì không cần Node trên bus; nếu có, hãy đánh dấu nó là bus, hoặc gỡ ra. Khi chỉ có Node, bạn có thể đặt một Node trên bus để thấy nó: bấm vào nó, rồi *Bus*. Khi đó nó được để ngoài phép phân tích và vẽ bằng viền, như khi nghe trên track riêng. Nếu để nó là một phần bình thường, các phần đi qua bus đó sẽ bị đọc nhỏ hơn nhiều.

Khi MixDome thấy một phần mà các phần khác giải thích được, nó hỏi phần đó có phải bus không, với các nút *Đánh dấu là bus* và *Đây là một phần*. Cho tới khi bạn trả lời, phần đó được để ngoài phép phân tích. *Đây là một phần* báo cho MixDome không hỏi về nó nữa.

### Return

Đặt một MixDome FX Return cuối cùng trên mỗi return hiệu ứng, như reverb hay delay. Nó là một Node được đánh dấu là return ngay từ lúc được thêm vào, nên không bao giờ bị coi là bus. Một Node trên return cũng làm như vậy khi bạn đánh dấu nó: bấm vào phần đó, rồi *Return*. Cách nào thì bạn cũng đổi được dấu trong cửa sổ, và dự án giữ lựa chọn của bạn. MixDome tính một return là một âm thanh riêng, vì đầu ra của reverb không chỉ là các send của nó được tăng lên, nên âm thanh của return được giải thích và không làm các phần kém chắc. Nó được vẽ bằng viền.

Một return không có Node là âm thanh không thuộc Node nào: bus hay master mà nó đi vào nghe thấy nhiều hơn các phần của nó cộng lại, và các phần vang cùng nó bị vẽ mờ.

## Dùng cho đúng

- **Đặt Node trên mọi nguồn âm thanh.** Mọi track có phát, và một FX Return trên mỗi return. MixDome nghe bản mix như tổng của những gì nó biết; cái nó không biết làm phần còn lại kém chắc.
- **Cho nó thời gian.** Khoảng 10 giây sau khi mở cửa sổ, sau khi một phần bắt đầu và sau khi bạn chỉnh bản mix. Hãy phát liền một đoạn thay vì nhảy qua lại: mỗi lần nhảy, phép đọc bắt đầu lại.
- **Đọc phần chắc như phép đo, phần mờ như gợi ý.** Ký hiệu của một phần mờ cho biết loại vướng mắc; chi tiết của nó nói rõ là gì, và thường nói cả việc nên làm.
- **So sánh, thay vì nhìn chằm chằm.** Bấm *Chụp A*, đổi một thứ, rồi *So sánh*: mỗi phần dịch bao xa dễ phán đoán hơn là nó đang ở đâu.
- **Thu hẹp cách nhìn, không phải bản mix.** *Chỉ xem* và *Theo dõi* chỉ đổi những gì được vẽ, nên bạn có thể nhìn từng bus một trong khi vẫn nghe cả bản mix.
- **Tạm bypass những gì làm âm thanh trôi theo thời gian khi đọc.** Wow và flutter của tape, vibrato và điều biến mạnh là những thứ MixDome theo kém nhất. Hãy bypass chúng trong lúc đọc sân khấu, rồi bật lại: chúng hầu như không đổi mức.
- **Đặt *Mức nghe* đúng với mức bạn thực sự nghe,** để độ cao của Thính giác và *Nghe tách* khớp với những gì bạn nghe.
- **Nhớ sân khấu là gì.** Gần nghĩa là to trong bản mix, không phải gần trong không gian. Độ cao là chỗ tai thấy mỗi phần, không phải chỗ nó nên nằm. Không có hình dạng nào là đúng cho một bản mix.

## Khi có gì đó trông không đúng

| Bạn thấy gì | Nên thử gì |
|---|---|
| Các phần đi qua một bus bị mờ với "!" | Bus thiếu một trong hai đầu, hoặc có gì đó đi vào nó mà không có Node. Dòng dưới thanh trên cùng nêu tên bus: đặt Bus First hay Bus Last còn thiếu trên cùng kênh, hoặc một Node trên track hay return chưa có. Một Bus First hay Bus Last bị bypass được tính là thiếu: hãy bật lại nó, hoặc bypass các hiệu ứng nằm giữa hai đầu thay vì vậy. |
| "Không tìm thấy" một bus "tại Stage" | Âm thanh của bus đi ra một ngõ khác, hoặc đi qua một kênh có hiệu ứng mà chưa có Bus First và Bus Last. |
| Một bus "có nhiều hơn các phần của nó cộng lại" | Có một track hay return đi vào nó mà không có Node (một Node bị bypass được tính là không có), hoặc một phần tới nó bằng đường thứ hai, như một send. |
| Các phần sau một bus bị mờ với "~" | Một hiệu ứng trên bus đó thêm âm thanh của riêng nó (reverb, chorus, widener) hoặc thay đổi nhanh (compressor đa dải làm việc mạnh). Hãy đọc chúng như gợi ý, hoặc bypass hiệu ứng trong lúc đọc. |
| Một bus "làm âm thanh trôi theo thời gian" | Một hiệu ứng trên nó làm âm thanh trôi theo thời gian hoặc quét bộ lọc (wow và flutter của tape, vibrato, độ trôi, auto-filter). Hãy tạm bypass nó khi đọc Stage. Thông báo tắt khoảng 15 giây sau khi bypass. |
| Phần lớn các phần cứ mờ với "…" | Hãy phát khoảng 10 giây. Nếu vẫn vậy, máy có thể đang quá bận: phần việc của Stage chạy ở mức ưu tiên dưới bình thường và nhường cho âm thanh. |
| Hai phần mờ với "≈" và một phần ghi "Chung âm thanh với" phần kia | Chúng nghe gần như giống hệt, như một bản double. Mức của hai phần cộng lại là đúng; cách chia giữa chúng thì kém chắc hơn. |
| Khi chỉ có Node, thanh trên cùng ghi "Sau khâu xử lý Stage không theo được" | Stage nằm sau compressor, limiter hay tape. Hãy đặt Bus First và Bus Last trên bus đó, hoặc dời Stage lên đầu master và thêm một Node After master. Một return reverb hay delay không có Node cũng có thể trông như vậy. |
| Khi chỉ có Node, con số cứ thấp | Có âm thanh không thuộc Node nào: một track hay return không có Node, tiếng ồn, hoặc một hiệu ứng có điều biến. Ngay sau khi Stage khởi động, hai phần nghe gần giống nhau bắt đầu cùng lúc có thể mất 20 giây hoặc hơn. |
| Các phần đi qua một bus bị đọc nhỏ hơn nhiều | Một Node trên bus chưa được đánh dấu là bus. Bấm vào nó và chọn *Bus*, hoặc gỡ nó ra khi bus đã có Bus First và Bus Last. |
| Một phần hiện "?" | MixDome hỏi nó có phải bus không, hoặc nó có chứa cả bản mix không. Hãy bấm vào và trả lời; cho tới lúc đó nó được để ngoài phép phân tích. |
| Một phần không có trên sân khấu | Xem trong danh sách: có thể nó thấp hơn phần to nhất quá mức *Ẩn dưới*, đang im lặng, chưa nghe thấy, không được theo dõi (con mắt tắt) hoặc bị một chỉ xem loại ra. |
| Mọi phần đều hiện "○" | DAW đang phát ở tốc độ khác bình thường, hoặc MixDome chưa nghe được một giây của các phần. |
| Cửa sổ ghi "Đang chờ Stage…" | Không có MixDome Stage nào chạy trong phiên này. Hãy đặt một Stage trên master. |
| Cửa sổ báo không khởi động được WebView2 | Cài WebView2 Runtime của Microsoft (xem [Bạn cần gì](#bạn-cần-gì)). |
| Trong Cubase, một Node đã bypass vẫn còn trên sân khấu | Cubase vẫn gọi plug-in đã bypass. Hãy tắt (deactivate) Node thay vì bypass (xem [Host](#host)). |

## Giới hạn đã biết

- **Tape có wow và flutter vặn rất cao không được nhận ra.** Abbey Road J37 với wow và flutter vặn rất cao làm âm thanh lắc khoảng 0,5 ms, hai mươi lần mỗi giây, nhanh và sâu hơn mức MixDome theo được. Bus đó không được gọi tên là làm âm thanh trôi theo thời gian; các phần của nó vẫn mờ với lý do chung (~). Ở độ sâu thông thường, tape như vậy được theo. Hãy bypass nó khi đọc sân khấu.
- Chorus, reverb hay widener trên một bus thêm âm thanh của riêng nó, còn compressor đa dải làm việc mạnh thay đổi nhanh hơn mức MixDome theo được: các phần sau chúng bị để mờ.
- Một phần tới bản mix bằng hai đường cùng lúc, như một send trước fader tới một bus song song, bị vẽ mờ.
- Một return reverb hay delay không có Node là âm thanh không thuộc Node nào, và các phần vang cùng nó bị vẽ mờ.
- Khi có Bus First và Bus Last, sân khấu hiện khoảng 1,5 giây sau khi bạn nghe, và các phần trở nên chắc chắn khoảng 10 giây sau khi mở cửa sổ hoặc chỉnh bản mix. Một phần vừa chắc chắn còn được vẽ đậm sau 2 giây nữa, nên một phần chỉ chắc trong những khoảnh khắc ngắn sẽ vẫn mờ.
- MixDome nghiêng về phía vẽ mờ: nhiều phần mờ có con số đúng. Trong những phiên xử lý nặng trên mọi bus, có thể chỉ ít phần được vẽ là chắc chắn.
- Hai Node mang tín hiệu gần như giống nhau, như một take double hay hai micro trên cùng một nguồn, chia đúng tổng mức của chúng nhưng không chia đúng phần của từng Node.
- Hai phần nghe gần giống nhau bắt đầu cùng lúc, như hai phần piano trong đoạn intro, có thể mất 20 giây hoặc hơn để được tính ra sau khi Stage khởi động.
- Khi chỉ có Node, khâu xử lý sau các Node làm mức thay đổi theo thời gian thì không theo sát được: các phần bị nó đổi mức được vẽ mờ. Có Node After master thì sân khấu hiện trễ một chút, bằng độ trễ của khâu xử lý trên master. Với 256 phần, một lần kéo fader trong nửa phút đầu sau khi Stage khởi động có thể mất khoảng 13 giây để theo kịp.
- Trong trường hợp nặng nhất, phần việc tính các bus dùng quá mức đặt ra: khoảng 9 % một lõi với 64 phần so với 5 %, và 20 % với 128 so với 12 %. Ở 128 phần nó có thể chạm giới hạn 20 %, khi đó vài phần nhỏ nhất bị để mờ.
- Mức không phải là khoảng cách. Những gì làm một phần nghe gần hay xa, như reverb hay độ bật (attack) của nó, không được đo.
- Thính giác giả định loa đặt trước mặt bạn và thính lực bình thường. Nó không mô hình hoá việc pan giúp nghe tách một phần ra dễ hơn, hay việc bạn quen bản nhạc đến đâu. Khi không có Bus First và Bus Last hay Node After master, nó làm việc với mức tại Stage, trước xử lý master. Mức nghe tách lấy từ một bài kiểm tra với giọng hát chính, guitar, bass và piano; với trống và hiệu ứng, đó là cùng mô hình, không phải một con số đã được kiểm chứng.
- Chỉ stereo: âm thanh vòm không được vẽ.
- Hiện chỉ có Windows và VST3: chưa có macOS, AU, AAX hay CLAP.
- Đã thử trong REAPER 7.86. Bus First, Bus Last và FX Return chưa được thử trong một phiên đầy đủ ở các DAW khác (xem [Host](#host)).

## Host

Phiên bản 0.0.3 đã được thử trong REAPER 7.86 trên Windows 11. Trước khi được làm, cách nó căn hai đầu của một bus với các Node đã được thử bằng một plug-in thử trong REAPER 7.85, Cubase LE 15 và Fender Studio Pro 8, và khớp tới từng mẫu trong cả ba. Phiên bản 0.0.1 đã được thử trong cả ba, và các ghi chú dưới đây lấy từ những lần thử đó. Các DAW khác nạp được plug-in VST3 hẳn cũng chạy được; rất mong nhận được phản hồi về chúng.

Bus First và Bus Last được ghép theo tên và số thứ tự của kênh mà DAW cho biết; trong DAW không cho biết cả hai, hai bus cùng tên được ghép theo thứ tự MixDome gặp chúng.

| Host | Phiên bản | Ghi chú |
|---|---|---|
| REAPER | 7.85 và 7.86 | Plug-in bị bypass hoàn toàn không được gọi. Một Node bị bypass được tính là thiếu: phần của nó im lặng, còn âm thanh của track, vẫn đang phát, là âm thanh không thuộc Node nào. Một Bus First hay Bus Last bị bypass được tính là thiếu (xem [Bus](#bus)), và một Stage bị bypass làm sân khấu dừng lại. |
| Cubase | LE 15 | Plug-in bị bypass vẫn được gọi, nên một Node bị bypass vẫn đo và vẫn ở trên sân khấu. Để gỡ nó ra, hãy tắt nó (Alt-click vào nút bypass). Nút mute của track tác động sau các hiệu ứng, nên Node trên một track bị mute vẫn nghe track đó trong khi bản mix thì không; khi đó MixDome không thấy dấu vết nào của phần đó trong bản mix và không cho nó mức nào. |
| Fender Studio Pro | 8 | Plug-in bị bypass không được gọi, như trong REAPER. Khi mở một bài hát, Studio Pro đôi khi nạp mọi plug-in hai lần rồi dùng bộ thứ hai. MixDome đi theo bộ đang dùng, nên mỗi phần giữ nguyên danh tính và thiết lập. Khi bạn đóng một bài hát như vậy, Studio Pro có thể hỏi hai lần có lưu không. |

Một phiên DAW có một sân khấu. Một MixDome Stage thứ hai, chẳng hạn trong một tab dự án thứ hai, cho âm thanh đi qua và hiện sân khấu của Stage thứ nhất. Một phiên chứa được tối đa 512 Node.

## Tài nguyên dùng

Đo trên AMD Ryzen 7 5700X3D.

- Một Node, Bus First hay Bus Last dùng khoảng 0,05 % một lõi xử lý ở 48 kHz (tới 0,1 % ở 96 kHz), kể cả việc chép âm thanh của nó cho Stage. Nó nghỉ khi gặp im lặng, và gần như không dùng gì khi phiên không có Stage hay khi DAW đang render.
- Phần việc của Stage chạy trên hai luồng riêng, không bao giờ trên luồng âm thanh, và ở mức ưu tiên dưới bình thường, để trên một máy đang bận thì hình ảnh chậm lại chứ âm thanh thì không.
  - So các phần với bản mix: khoảng 4,3 % một lõi với 64 phần (5,1 % nếu mọi phần đều stereo), 9,8 % với 128 (13,2 %) và 30 % với 256.
  - Tính các bus từ âm thanh, khi có Bus First và Bus Last: khoảng 9 % một lõi với một bản mix thật, và tới khoảng 15 % với các bản mix có compressor đa dải trên mọi bus. Trường hợp nặng nhất, mọi phần đều stereo và phát liên tục: khoảng 9 % với 64 phần và 20 % với 128. Nó không bao giờ dùng quá khoảng 20 % một lõi, và giảm còn khoảng 1 % khi cửa sổ của Stage đóng, 0,3 % khi DAW dừng.
  - Nó giữ khoảng 16 MB bộ nhớ với 64 phần và 40 MB với 128 cho phép so, và tới 450 MB với 128 phần cho các bus lúc bận nhất.
- Mỗi phiên DAW giữ trước 65,3 MB bộ nhớ cho đường nối giữa các plug-in và Stage, và Windows chỉ cấp phát bộ nhớ cho những plug-in đang dùng, khoảng 127 KB mỗi cái. Mỗi plug-in giữ mấy giây âm thanh gần nhất cho Stage, 1,2 MB ở 44,1 và 48 kHz. Khi cửa sổ của Stage mở, nó chạy trong các tiến trình riêng của Microsoft Edge WebView2; khi đóng thì không có gì chạy cho nó.

## Quyền riêng tư

MixDome không gửi gì đi đâu cả, và trang của Stage không nạp gì từ bên ngoài plug-in. Nó không cần tài khoản. Nó không ghi gì lên đĩa ngoài những gì DAW lưu cùng dự án của bạn và dữ liệu riêng của cửa sổ trong `%LOCALAPPDATA%\MixDome`.

## Gỡ cài đặt

Mở *Settings > Apps > Installed apps* của Windows, tìm MixDome và chọn *Uninstall*. Trình gỡ hỏi có xoá cả dữ liệu của cửa sổ trong `%LOCALAPPDATA%\MixDome` không. Trình gỡ chỉ thấy dữ liệu của tài khoản đang chạy nó: nếu Windows hỏi mật khẩu của một tài khoản khác để chạy trình gỡ, dữ liệu của bạn vẫn còn, và bạn có thể tự xoá thư mục đó.

Nếu bạn chép plug-in từ tệp zip, hãy xoá `MixDome.vst3` khỏi `C:\Program Files\Common Files\VST3`.

Các dự án đã lưu với MixDome vẫn mở được khi không có nó. DAW sẽ báo thiếu plug-in, và âm thanh không đổi.

## Cách MixDome hoạt động

Nói ngắn gọn: mỗi Node và mỗi đầu bus giữ mấy giây âm thanh gần nhất của nó trong vùng nhớ dùng chung trên máy tính của bạn. Stage căn những âm thanh này theo thời gian với những gì nó nghe, tìm ra từ âm thanh phần nào đi vào bus nào, và học xem mỗi bus làm gì với tổng của nó (một bộ lọc, một độ lợi thay đổi, một độ trễ trôi) từ hai đầu của bus. Sau đó nó đưa từng phần, riêng rẽ, qua fader, các bus và master của nó, và đo phần đó tại chỗ đặt Stage. Mỗi bước có thể sai bao nhiêu được cộng lại thành độ ngờ của phần đó tính bằng dB; một phần là chắc chắn khi độ ngờ này không quá 1 dB. Độ cao ở chế độ Thính giác lấy từ mô hình độ to của Moore và Glasberg; những gì che một phần, từ mô hình che của Moore, Glasberg và Baer.

Không có gì bị giấu: toàn bộ thiết kế, cùng các con số và những gì đã thử rồi bỏ, có trong [DESIGN.md](DESIGN.md); cách MixDome được kiểm thử, các bản mix dựng sẵn và cách chấm điểm chúng, trong [docs/TECHNICAL.md](docs/TECHNICAL.md); những gì sắp tới trong [ROADMAP.md](ROADMAP.md); và mọi thay đổi trong [CHANGELOG.md](CHANGELOG.md). Các tài liệu này viết bằng tiếng Anh.

## Miễn trừ trách nhiệm

MixDome là một công cụ hỗ trợ đo. Nó không kèm bất kỳ bảo đảm nào, trong phạm vi pháp luật cho phép (xem mục 15 và 16 của [giấy phép](LICENSE)). Các con số của nó là ước lượng tính ra từ âm thanh, với những giới hạn nêu ở trên; chúng có thể sai, nhất là với các phần mờ và trong những phiên không giống những phiên nó đã được thử. Đừng chỉ dựa vào nó cho những quyết định quan trọng: hãy nghe, và kiểm tra trên những hệ thống mà nhạc của bạn sẽ được phát. MixDome không phán xét bản mix hay hay dở, và không gì nó cho thấy là lời khuyên về âm nhạc của bạn.

VST và Cubase là nhãn hiệu của Steinberg Media Technologies GmbH. REAPER là nhãn hiệu của Cockos Incorporated. Abbey Road và J37 là nhãn hiệu của chủ sở hữu tương ứng, các tên sản phẩm khác ở đây cũng vậy. MixDome không do công ty nào trong số này làm ra, bảo trợ hay có liên hệ.

## Hỗ trợ, góp ý và đóng góp

Mở một issue trên [trang GitHub của MixDome](https://github.com/VerkCoding/MixDome/issues). Hãy ghi kèm DAW và phiên bản của nó, phiên bản Windows, và bạn đã làm gì, thấy gì. Một ảnh chụp cửa sổ sẽ giúp ích, với *Giới thiệu > Hiện chi tiết phân tích* được bật nếu các con số trông không đúng. Một phiên mà một phần được vẽ là chắc chắn lại sai rõ ràng là báo cáo có ích nhất. Bạn có thể viết bằng tiếng Việt hoặc tiếng Anh.

Để tự build MixDome hoặc góp phần làm nó, xem [CONTRIBUTING.md](CONTRIBUTING.md).

## Giấy phép

- MixDome được cấp phép theo [GNU Affero General Public License v3.0 only](LICENSE). Hãy dùng nó cho mọi công việc âm thanh, có trả tiền hay không: nhạc, bản mix và bản render bạn làm ra với nó là của bạn.
- Tên "MixDome" không được cấp phép theo AGPL. Một phiên bản đã sửa đổi phải dùng tên khác.
- Có kèm Steinberg VST3 SDK (giấy phép MIT), [choc](https://github.com/Tracktion/choc) (giấy phép ISC) cùng bộ nạp WebView2 của Microsoft (giấy phép phân phối lại của Microsoft), [three.js](https://threejs.org/) (giấy phép MIT), và, dưới dạng dữ liệu, các con số của mô hình độ to đứng sau Thính giác lấy từ hai bản cài đặt mở của nó (BSD-2-Clause và GPL-3.0). Xem [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- Để có điều khoản cấp phép khác, hãy liên hệ tác giả.

Copyright (C) 2026 VerkCoding.

### Quyền bổ sung cho bộ nạp WebView2

Cửa sổ của Stage khởi động Microsoft Edge WebView2 qua bộ nạp của Microsoft, một tệp nhị phân không có mã nguồn. Vì vậy giấy phép của MixDome mang thêm quyền bổ sung dưới đây. Văn bản có hiệu lực là bản tiếng Anh:

> Additional permission under GNU AGPL version 3 section 7
>
> If you modify this Program, or any covered work, by linking or combining it with Microsoft's WebView2 loader (WebView2Loader.dll, or a modified version of it, also where it is carried inside the Program as data and loaded from memory), containing parts covered by the terms of the Microsoft WebView2Loader.dll redistributable file license, the licensors of this Program grant you additional permission to convey the resulting work.

Tạm dịch: nếu bạn sửa đổi Chương trình này, hay bất kỳ tác phẩm nào thuộc phạm vi giấy phép, bằng cách liên kết hoặc kết hợp nó với bộ nạp WebView2 của Microsoft (WebView2Loader.dll, hoặc một phiên bản đã sửa đổi của nó, kể cả khi nó được mang bên trong Chương trình dưới dạng dữ liệu và nạp từ bộ nhớ), có chứa những phần thuộc điều khoản của giấy phép tệp phân phối lại Microsoft WebView2Loader.dll, thì những người cấp phép của Chương trình này cho bạn thêm quyền chuyển giao tác phẩm thu được.
