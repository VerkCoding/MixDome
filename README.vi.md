# MixDome

[English](README.md) | Tiếng Việt

MixDome cho thấy sân khấu của bản mix theo không gian 3D trong lúc bản mix phát: mỗi phần đứng ở đâu từ trái sang phải, nằm cao hay thấp theo tần số, mức của nó trong bản mix, và nó rộng đến đâu. MixDome cũng cho biết nó chắc chắn về các con số này đến đâu, và chỉ vẽ đậm một phần khi đã chắc.

[![Cửa sổ của Stage khi một bài hát đang phát: sân khấu 3D, phần Trumpet được chọn, rồi góc nhìn Trên và Trước](docs/images/stage-vi.webp)](docs/images/stage-vi.mp4)

*Hai mươi giây của một bài hát trong REAPER, không có tiếng ([bản video](docs/images/stage-vi.mp4)). Mỗi track và mỗi return có một Node, và thêm một Node nữa ở cuối track master, nên sân khấu cho thấy các phần như khi nghe. Các khâu xử lý dynamics trên bus của bài này được bypass, vì Stage [chưa theo được chúng](#giới-hạn-đã-biết).*

MixDome gồm hai plug-in VST3 trong một tệp:

- **MixDome Node** đặt cuối cùng trên mỗi track bạn muốn có trên sân khấu. Nó đo track và cho âm thanh đi qua nguyên vẹn.
- **MixDome Stage** đặt trên track master, trước mọi khâu xử lý ở đó. Nó đo bản mix, đọc mọi Node và vẽ sân khấu trong cửa sổ của nó.

MixDome không bao giờ thay đổi âm thanh, bản mix hay dự án của bạn. Nó chỉ chạy trên máy tính của bạn, không gửi gì qua mạng và không cần tài khoản. Đây là phần mềm tự do, mã nguồn mở, theo giấy phép AGPL-3.0.

Phiên bản 0.0.2.5 là bản beta cho Windows. Nó chỉ thay đổi cửa sổ của 0.0.2: thêm tiếng Việt bên cạnh tiếng Anh, thêm hai giao diện, và một bố cục mà không gì xê dịch khi các con số thay đổi. Bản này đã được thử trong REAPER, và phiên bản 0.0.1 còn được thử trong Cubase và Fender Studio Pro (xem [Host](#host)). Các DAW khác nạp được plug-in VST3 hẳn cũng chạy được, và rất mong nhận được phản hồi về chúng.

VST và Cubase là nhãn hiệu của Steinberg Media Technologies GmbH. REAPER là nhãn hiệu của Cockos Incorporated. Các tên sản phẩm khác là nhãn hiệu của chủ sở hữu tương ứng. MixDome không do công ty nào trong số này làm ra.

Bản tiếng Anh ([README.md](README.md)) là bản gốc; nếu hai bản khác nhau, hãy theo bản tiếng Anh.

## Mục lục

- [Bạn cần gì](#bạn-cần-gì)
- [Cài MixDome](#cài-mixdome)
- [Phiên làm việc đầu tiên](#phiên-làm-việc-đầu-tiên)
- [Đặt plug-in ở đâu](#đặt-plug-in-ở-đâu)
- [Đọc sân khấu](#đọc-sân-khấu)
- [Phần chắc và phần mờ](#phần-chắc-và-phần-mờ)
- [Thanh trên cùng](#thanh-trên-cùng)
- [Chi tiết của một phần](#chi-tiết-của-một-phần)
- [Danh sách](#danh-sách)
- [Xử lý master](#xử-lý-master)
- [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)
- [Bus và return](#bus-và-return)
- [Cửa sổ](#cửa-sổ)
- [Khi có gì đó trông không đúng](#khi-có-gì-đó-trông-không-đúng)
- [Một Stage cho mỗi phiên](#một-stage-cho-mỗi-phiên)
- [Host](#host)
- [Tài nguyên dùng](#tài-nguyên-dùng)
- [Quyền riêng tư](#quyền-riêng-tư)
- [Gỡ cài đặt](#gỡ-cài-đặt)
- [Giới hạn đã biết](#giới-hạn-đã-biết)
- [Hỗ trợ và góp ý](#hỗ-trợ-và-góp-ý)
- [Giấy phép](#giấy-phép)

## Bạn cần gì

- Windows 64-bit. Đã thử trên Windows 11; chưa thử trên Windows 10.
- Một DAW nạp được plug-in VST3.
- Microsoft Edge WebView2 cho cửa sổ của Stage. Windows 11 đã có sẵn. Nếu cửa sổ báo không khởi động được WebView2, hãy cài "WebView2 Runtime" của Microsoft (bản Evergreen, từ trang WebView2 của Microsoft) rồi mở lại cửa sổ. Các Node và Stage vẫn đo khi không có nó; chỉ cửa sổ cần nó.

## Cài MixDome

Bằng trình cài đặt: đóng DAW, rồi chạy `MixDome-0.0.2.5-setup.exe`. Trình cài cần quyền quản trị và đặt `MixDome.vst3` vào `C:\Program Files\Common Files\VST3`, thư mục mà mọi DAW đều quét. Phải đóng DAW vì Windows không cho một chương trình thay một plug-in mà chương trình khác đang nạp.

Bản beta này chưa được ký số, nên Windows có thể hiện "Windows protected your PC" khi bạn chạy trình cài. Nếu bạn tải nó từ trang GitHub của MixDome, hãy chọn *More info*, rồi *Run anyway*.

Từ tệp zip: chép thư mục `MixDome.vst3` trong tệp zip vào `C:\Program Files\Common Files\VST3`. Windows sẽ hỏi quyền quản trị.

Sau đó để DAW tìm thấy các plug-in:

- REAPER: *Options > Preferences > Plug-ins > VST*, rồi *Re-scan*.
- Cubase và Studio Pro tự tìm plug-in mới mỗi lần khởi động.

Cả hai plug-in nằm dưới tên VerkCoding, trong nhóm analyzer.

## Phiên làm việc đầu tiên

1. Đặt MixDome Node lên mỗi track bạn muốn có trên sân khấu, cuối cùng trong chuỗi hiệu ứng của track. Trên một track có hơn hai kênh, nó đo hai kênh đầu.
2. Đặt thêm một Node cuối cùng trên mỗi return hiệu ứng, như reverb hay delay. Khi nó hiện trong cửa sổ, bấm vào nó và chọn *Return* (xem [Bus và return](#bus-và-return)).
3. Đặt MixDome Stage lên track master (trong một số DAW gọi là output channel hay Main), đầu tiên trong chuỗi hiệu ứng, trước mọi khâu xử lý ở đó. Nếu các track của bạn đi qua một bus hay folder có xử lý riêng trước master, như một bus premaster có compressor hay limiter, hãy đặt Stage đầu tiên trên bus đó.
4. Nếu master có xử lý sau Stage, như compressor, limiter, tape hay một chuỗi mastering, hãy đặt thêm một MixDome Node cuối cùng trên master, sau mọi thứ, và đặt nó là *After master* (xem [Xử lý master](#xử-lý-master)). Khi đó sân khấu cho thấy các phần như bạn nghe.
5. Mở cửa sổ của Stage và phát nhạc.

Mỗi phần hiện ra ngay khi nghe thấy. Trong giây đầu tiên, nó được vẽ như khi nghe trên track riêng, đánh dấu "riêng". Trong vài giây sau đó, nó được vẽ mờ và đánh dấu "đang đo", cho tới khi MixDome chắc về các con số của nó. Sau đó nó được vẽ đậm, trừ khi có gì đó làm các con số kém chắc, và chi tiết của nó sẽ nói đó là gì.

## Đặt plug-in ở đâu

MixDome tính ra chỗ của mỗi phần bằng cách so các phần với bản mix. Nó không đọc routing nào từ DAW, nên nó chạy như nhau trong mọi host, và nó cần nghe thấy mọi nguồn âm thanh trong bản mix.

| Trong phiên của bạn | Đặt ở đó |
|---|---|
| Mỗi track có phát | Một Node, cuối cùng trong chuỗi hiệu ứng của track |
| Mỗi return hiệu ứng (reverb, delay) | Một Node, cuối cùng trên return, đánh dấu *Return* |
| Một bus hay group bạn cũng muốn xem | Một Node, cuối cùng trên bus, đánh dấu *Bus*. Các track trong đó giữ Node riêng của chúng. |
| Master | Stage, đầu tiên trong chuỗi hiệu ứng |
| Một bus premaster có xử lý riêng | Stage, đầu tiên trên bus đó thay vì trên master |
| Compressor, limiter, tape hay chuỗi mastering trên master | Thêm một Node, cuối cùng trên master sau mọi thứ, đặt là *After master* |

Trên một track, Node nghe mọi thứ mà các hiệu ứng của track làm, kể cả compressor, nên hãy đặt nó sau tất cả.

Giữa các Node và Stage, MixDome theo được fader và pan, các nút chỉnh độ rộng, đảo cực, xử lý mid/side, bộ mở rộng stereo, EQ và các bus mà các phần đi qua. Đồng hồ đo đặt sau Stage không gây hại gì.

Nó không theo được những khâu xử lý giữa các Node và Stage làm mức thay đổi theo thời gian: compressor, limiter, saturation hay tape. Khi Stage phát hiện một khâu như vậy, nó vẽ các phần mờ, là chưa chắc, và thanh trên cùng ghi "Sau khâu xử lý Stage không theo được". Trên master, hãy giữ Stage trước khâu xử lý đó và thêm một Node After master. Compressor trên một bus đứng sau Node của các track trong bus thì hiện chưa theo được, và các phần đi qua nó được vẽ mờ.

## Đọc sân khấu

| Bạn thấy gì | Nghĩa là gì |
|---|---|
| Trái hay phải | Nơi bạn nghe thấy phần đó. Hai loa đứng ở 30° mỗi bên. |
| Thấp hay cao | Nơi bạn nghe thấy phần đó theo tần số, từ 20 Hz ở sàn tới 20 kHz ở đỉnh (xem [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)). Thang đo nằm trên bức tường phía sau. Tai bạn và tweeter của hai loa ở 3 kHz, nơi tai nhạy nhất, nên một phần được vẽ cao hơn tai bạn là được nghe trên 3 kHz. |
| Gần và to, hay xa và nhỏ | Mức của phần đó trong bản mix, so với cả bản mix. Các vòng trên sàn đánh dấu 0, -10, -20 và -30 dB. Phần nhỏ hơn cũng được vẽ mờ hơn. Đây là mức, không phải khoảng cách: một phần nhỏ được vẽ ở xa phía sau dù nó nghe ra sao. |
| Kéo dãn ngang | Một phần rộng: kênh trái và kênh phải của nó ít điểm chung. Một phần mono thì tròn. |
| Chỉ có viền | Một bus hoặc một return. |
| Mờ, nhãn in nghiêng | Còn đang đo, hoặc chưa chắc. Nhãn và chi tiết của nó cho biết là trường hợp nào (xem [Phần chắc và phần mờ](#phần-chắc-và-phần-mờ)). |
| Một vệt trên sàn | Chỗ phần đó đứng, với một đường thẳng lên tới nó, để đọc được trái, phải và mức từ mọi góc nhìn. |
| Một thanh đứng mảnh | Ở chế độ Thính giác, trên phần đang chọn hoặc đang được trỏ chuột: từ chỗ một phần tư độ to của nó nằm dưới tới chỗ ba phần tư nằm dưới. |

Ô *Chú giải* ở góc cửa sổ tóm tắt những điều này.

Mỗi phần được vẽ ở chỗ bản mix đặt nó: sau fader, pan và độ rộng của nó, các bus nó đi qua và các hiệu ứng trên đường đi như EQ hay bộ mở rộng stereo. Cho tới khi MixDome nghe được khoảng một giây của một phần, nó vẽ phần đó như khi nghe trên track riêng, trước fader và pan, và đánh dấu "riêng". Một phần im lặng sẽ lùi ra sau và mờ dần.

## Phần chắc và phần mờ

MixDome thà vẽ mờ một phần đúng còn hơn vẽ đậm một phần sai. Một phần chỉ được vẽ đậm khi tất cả các điều sau đều đúng:

- MixDome đã có phần đó ít nhất 4 giây, và mức của nó trong bản mix giữ trong khoảng 0,5 dB suốt 2 giây gần nhất;
- độ tin cậy của nó từ 95 % trở lên (xem [Chi tiết của một phần](#chi-tiết-của-một-phần));
- các Node giải thích được từ 95 % bản mix trở lên ở chỗ nó vang lên;
- không có gì sau các Node đổi mức theo cách Stage không theo được, và không có nhiều phần bản mix đến từ chỗ không có Node;
- phần lớn âm thanh của nó nằm ở chỗ phần còn lại của bản mix không to hơn nhiều.

Nếu không, nó được vẽ mờ và đánh dấu:

- *đang đo*: MixDome còn đang chốt phần này. Việc này mất khoảng 4 giây sau khi một phần bắt đầu và sau khi Stage khởi động hoặc được dời chỗ, và khoảng 2 giây sau khi mức của nó đổi, như khi kéo fader.
- *chưa chắc*: có điều gì đó làm các con số của nó kém chắc chắn. Chi tiết của nó nêu lý do, mỗi lý do một dòng:
  - khâu xử lý sau các Node đổi mức của các phần theo cách Stage không theo được, như compressor, limiter hay tape sau chúng (một return reverb hay delay không có Node cũng có thể trông như vậy);
  - phần lớn bản mix không đến từ Node nào, và MixDome có thể nhầm một phần trong đó là của phần này;
  - một phần khác nghe gần như giống hệt, như một bản double hay micro thứ hai trên cùng nhạc cụ;
  - các Node giải thích được dưới 95 % bản mix ở chỗ nó vang lên: ở đó có âm thanh không thuộc Node nào, hoặc có một phần MixDome chưa khớp được, như khi hai phần nghe gần giống nhau bắt đầu cùng lúc;
  - phần lớn nó nằm ở chỗ phần còn lại của bản mix to hơn nhiều, nên mức của nó ở đó khó đọc chính xác.
- *riêng*: chưa được tính ra từ bản mix, nên được vẽ như khi nghe trên track riêng.

Các con số của một phần mờ vẫn có trong chi tiết của nó, đánh dấu "đang đo" hoặc "chưa chắc": hãy đọc chúng như một gợi ý, không phải một phép đo. Vì MixDome nghiêng về phía vẽ mờ, một reverb trên return không có Node, hay nhiều phần có mức đổi cùng nhau, có thể làm mờ cả những phần có con số đúng.

Chi tiết của một phần còn có thể mang các dấu sau:

- *im lặng*: lúc này không nghe thấy gì từ nó. Nó lùi ra sau và mờ dần.
- *ngược pha*: kênh trái và phải của nó ngược pha. Nó nghe rộng hơn cả hai loa, và hai kênh triệt tiêu nhau khi nghe mono.
- *đồng hồ riêng*: vị trí phát của host không đi theo âm thanh (tốc độ phát khác bình thường), nên nó không được dùng để căn với bản mix.

## Thanh trên cùng

Từ trái sang phải, thanh trên cùng cho thấy trạng thái, điểm mà sân khấu được đo, và các Node giải thích được bao nhiêu phần bản mix, rồi tới các nút. Mỗi mục có chỗ riêng, bề rộng chỉ phụ thuộc bề rộng cửa sổ, nên không gì trên thanh xê dịch trong lúc nhạc phát.

Trạng thái đếm các phần, ví dụ "Nghe thấy 10 phần, 2 đang đo, 1 không vẽ": các phần đang nghe thấy, bao nhiêu trong số đó còn đang đo, và bao nhiêu không được vẽ vì nằm thấp hơn phần to nhất quá mức *Ẩn dưới* (xem [Cửa sổ](#cửa-sổ)). Nó cũng có thể ghi:

- "Đang chờ Stage…": không có MixDome Stage nào đang chạy trong phiên DAW này. Điều này xảy ra, chẳng hạn, khi cửa sổ thuộc về một Stage thứ hai và Stage thứ nhất đã bị gỡ.
- "Chưa có Node nào", hoặc "Lúc này không nghe thấy gì".
- "Host đang render": trong lúc DAW render, sân khấu trống. Nó trở lại khi DAW phát tiếp.

Điểm đo cho biết các con số của sân khấu được đo ở đâu:

| Thanh trên cùng ghi | Nghĩa là |
|---|---|
| Khi nghe, sau xử lý master | Một Node After master đang được dùng. Chú thích khi trỏ chuột cho biết khâu xử lý thêm vào bao nhiêu âm thanh không phải của các phần, như saturation và tiếng ồn. |
| Trước xử lý master | Không có Node After master. Sân khấu đúng cho bản mix trước xử lý master, mà bản mix đó có thể nghe khác. |
| Sau khâu xử lý Stage không theo được | Stage phát hiện compressor, limiter hay tape sau các Node. Các phần được vẽ mờ. Nếu nó nằm trên master, hãy đặt Stage trước nó và thêm một Node After master. Một return reverb hay delay không có Node cũng có thể trông như vậy: hãy đặt một Node cuối cùng trên mỗi return và đánh dấu Return. |

Con số, ví dụ "Node giải thích được 97 %", là phần công suất của bản mix mà các phần có Node giải thích được. Phần còn lại là âm thanh không thuộc Node nào: một track hay return không có Node, tiếng ồn, hoặc một hiệu ứng thay đổi theo thời gian, như reverb có điều biến hay doubler. Nó gần 100 % khi mọi track và return có phát đều có Node. Nó đổi từ xanh sang vàng hổ phách dưới 85 % và sang đỏ dưới 60 %. Khi phần lớn các phần đang nghe còn đang đo, nó ghi "đang đo", vì khi đó tự nó đã thấp. Nó cũng thấp một lúc sau khi các phần bắt đầu, cho tới khi MixDome khớp được chúng.

Một dòng dưới thanh trên cùng cho các con số của chính bản mix, ví dụ "Bản mix: ở giữa, rộng 64 %, tâm nghe 1,20 kHz", hoặc "Bản mix khi nghe" khi có Node After master. Trong lúc DAW render, dòng này cho biết sân khấu sẽ trở lại khi DAW phát tiếp. Khi DAW phát nhanh hơn hay chậm hơn bình thường, nó ghi "Host đang phát ở tốc độ khác": không căn được bản mix với các track, nên mọi phần được cho thấy như khi nghe trên track riêng.

Một thông báo dùng chính dòng đó, có dấu "!", với câu đầu tiên của nó:

- Khâu xử lý sau các Node đổi mức theo cách Stage không theo được: có thể là gì, và nên làm gì.
- Phần lớn bản mix không đến từ Node nào.
- "Các Node chỉ giải thích được 52 % bản mix": con số đã nằm dưới 60 % suốt 6 giây trong khi các phần đã ổn định.

*Xem thêm* mở toàn bộ thông báo dưới dòng đó, còn *Ẩn* đóng thông báo cho tới khi nguyên nhân của nó quay lại.

Trong một cửa sổ hẹp, như cửa sổ plug-in lúc mới mở, điểm đo ghi "Khi nghe", "Trước xử lý" hoặc "Xử lý không theo được", con số ghi "Giải thích 94 %", trạng thái chỉ ghi số phần đang nghe, và Cài đặt, Danh sách, Giới thiệu chỉ hiện biểu tượng. Hẹp hơn 760 pixel, trạng thái, điểm đo và con số xuống hàng thứ hai. Chú thích khi trỏ chuột luôn cho đủ nội dung.

## Chi tiết của một phần

Bảng bên phải có ba vùng, vùng này dưới vùng kia, mỗi vùng có chiều cao riêng: tên, màu và vai trò của phần đang chọn; các con số của phần đang được trỏ chuột, hoặc của phần đang chọn; và [danh sách](#danh-sách). Không gì trong vùng này làm xê dịch vùng khác.

Trỏ vào một phần, trên sân khấu hoặc trong danh sách, hoặc bấm vào nó, để xem các con số của nó. Chúng luôn nằm ở cùng chỗ:

| Ô | Cho biết gì |
|---|---|
| Nghe ở | Trái hay phải, tính bằng độ so với chính giữa. |
| Độ rộng | 0 % là một điểm, 100 % là từ loa này sang loa kia. |
| Mức | Phần đó so với cả bản mix, tính bằng dB. |
| Tâm nghe | Nơi tai nghe thấy nó: độ cao ở chế độ Thính giác. |
| Tâm phổ | Nơi công suất của nó nằm: độ cao ở chế độ Tín hiệu. |
| Độ to | Tính bằng sone: 2 sone nghe to gấp đôi 1 sone. |
| Nghe tách | Mức của nó cao hơn bao nhiêu so với điểm mà người nghe trung bình không còn nhận ra nó trong bản mix (xem [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)). |
| Độ tin cậy | Các con số của nó dựa trên chính bản mix đến đâu. Thấp hơn khi ít âm thanh của phần đó tới được bản mix, hoặc khi một phần khác nghe gần như giống hệt: khi đó MixDome dựa vào cách một bản mix thường được làm (một fader, một pan và cùng một chuỗi cho mọi phần) nhiều hơn là vào âm thanh. |
| Giải thích được | Các Node giải thích được bao nhiêu phần bản mix ở chỗ phần này vang lên. |

Ô nào MixDome chưa có số thì ghi "-". Các giá trị nó chưa chắc được in nghiêng, và một dấu cạnh tên cho biết lý do: "đang đo", "chưa chắc" hoặc "riêng", hay "lần nghe cuối" với một phần đã im lặng.

Dưới các ô là độ to của phần đó theo từng dải quãng tám, cùng những gì che nó (xem [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)). Dưới nữa, trong một khung cuộn được:

- các lý do của [Phần chắc và phần mờ](#phần-chắc-và-phần-mờ);
- nó có được nghe tách ra không, và những phần che nó nhiều nhất;
- *Chung âm thanh với* một phần khác, khi hai phần nghe gần như giống hệt trong bản mix, như một bản double, một bản sao hay hai micro trên cùng nhạc cụ. Mức của hai phần cộng lại là chắc; cách chia mức giữa chúng thì kém chắc hơn;
- nửa giữa độ to của nó nằm ở đâu;
- các con số của nó được đo ở đâu: trong bản mix sau fader, pan và độ rộng của nó, các bus nó đi qua và các hiệu ứng trên đường đi, và sau xử lý master khi có một Node After master đang được dùng.

Ở đầu bảng, với phần đang chọn, bạn có thể:

- gõ tên của nó (để trống thì nó lấy tên track như DAW đặt);
- chọn màu bằng nút tròn, hoặc *track* để lấy màu của track;
- đặt nó là gì: *Phần*, *Bus*, *Return* hay *After master*;
- *Ẩn* nó: nó rời sân khấu và nằm chờ trong danh sách dưới mục "Bạn đã ẩn", nơi *Hiện* đưa nó trở lại.

Khi chưa chọn phần nào, các nút này vẫn nằm nguyên chỗ, ở dạng mờ. Khi danh sách đóng, tên, màu, vai trò và các con số hiện trong một khung cỡ cố định ở góc dưới bên trái cửa sổ, trong lúc có một phần đang được chọn hoặc được trỏ chuột.

## Danh sách

Bảng bên phải liệt kê mọi phần cùng các con số của chúng. *Thứ tự*, ở đầu danh sách, chọn cách xếp:

- *Track* (mặc định): theo thứ tự track trong DAW, nên một hàng không bao giờ nhảy chỗ. Một phần đã im lặng, chưa nghe thấy, hoặc nằm thấp hơn phần to nhất quá mức *Ẩn dưới* vẫn giữ hàng của nó, ở dạng mờ, với lý do trong chú thích khi trỏ chuột.
- *Gần nhất*: theo mức trong bản mix, như trên sân khấu. Các phần không vẽ, các phần im lặng và các phần chưa nghe thấy nằm sau, dưới mục riêng. Thứ tự đổi nhiều nhất một lần mỗi giây, và đứng yên khi chuột ở trên danh sách, để cú bấm rơi đúng hàng bạn nhắm.

| Cột | Nghĩa là |
|---|---|
| # | Với *Track*, số thứ tự của track, nếu DAW cho biết. Với *Gần nhất*, chỗ của phần đó theo mức. |
| Phần | Tên của nó, theo màu của nó trên sân khấu. |
| L/R | Lệch về một loa bao xa. 100 % là ngay tại loa; hơn nữa là vượt ra ngoài loa. |
| Mức | Mức của nó trong bản mix, tính bằng dB. Thanh chạy từ -40 dB đến 0 dB. |
| Tâm | Tâm nghe ở chế độ Thính giác, tâm phổ ở chế độ Tín hiệu. |
| Rộng | 0 % là một điểm, 100 % là từ loa này sang loa kia. |

Hàng đầu tiên là cả bản mix, để so sánh: mức của các phần là so với nó. Ở cả hai cách xếp, bus và return, Node After master và các phần bạn đã ẩn nằm sau, dưới mục riêng. Các cột giữ nguyên bề rộng dù con số là gì.

Bấm đúp vào một tên để đổi tên phần đó.

## Xử lý master

Stage, đặt đầu tiên trên master, nghe bản mix trước khâu xử lý của master. Một compressor, limiter, saturation, tape hay chuỗi mastering ở đó làm thay đổi tương quan giữa các phần: trong một bài hát đã mix, khoảng một nửa số mức theo quãng tám của các phần đã dịch hơn 1 dB khi qua chuỗi mastering của nó.

Để xem các phần như bạn nghe sau khâu xử lý đó:

1. Giữ Stage đầu tiên trên master, hoặc đầu tiên trên bus premaster.
2. Đặt thêm một MixDome Node cuối cùng trên master, sau mọi thứ, kể cả sau limiter.
3. Trong cửa sổ của Stage, bấm vào Node đó và chọn *After master*. Khi MixDome thấy một Node chứa cả bản mix, nó tự hỏi bạn, với các nút *After master*, *Bus* và *Đây là một phần*. Cho tới khi bạn trả lời, Node đó được để ngoài phép phân tích.

Khi đó chỗ, độ rộng, mức và Thính giác của mọi phần đều là như khi nghe sau xử lý master, và thanh trên cùng ghi "Khi nghe, sau xử lý master". Node After master không được vẽ như một phần. Danh sách cho thấy nó dưới mục riêng, cùng khâu xử lý đổi mức bao nhiêu. Chỉ một Node được dùng làm After master; một Node thứ hai được đặt như vậy sẽ cho biết Node nào đang được dùng.

Vì khâu xử lý làm âm thanh trễ đi, khi đó sân khấu hiện trễ một chút: trong REAPER, sau một chuỗi mastering có độ trễ khoảng 0,16 giây, là khoảng một phần ba giây.

Nếu bạn dời Stage ra sau một khâu xử lý như vậy trong lúc bài hát đang phát, các phần sẽ mờ đi trong khoảng một giây. Nếu sau đó bạn dời nó về chỗ cũ, các phần có thể còn mờ trong khoảng 40 giây phát, và trong lúc đó thanh trên cùng nêu tên khâu xử lý.

## Thính giác và Tín hiệu

Hai nút trên thanh trên cùng chọn độ cao mang nghĩa gì:

- *Thính giác* (mặc định) đặt một phần ở nơi tai bạn thấy độ to của nó: tâm độ to của nó ở mức của nó trong bản mix, sau độ nhạy của tai với từng tần số ở mức bạn nghe. Một tiếng kick được nghe ở gần 1 kHz, từ tiếng click của nó, dù phần lớn công suất nằm ở tiếng thump.
- *Tín hiệu* đặt một phần ở nơi công suất của nó nằm: tâm phổ của nó. Cũng tiếng kick đó nằm ở gần 40 Hz.

Cột Tâm của danh sách đi theo lựa chọn này, và chi tiết của một phần cho cả hai. Ở chế độ Thính giác, phần đang chọn hoặc đang được trỏ chuột còn có một thanh mảnh từ chỗ một phần tư độ to của nó nằm dưới tới chỗ ba phần tư nằm dưới.

Thính giác giả định bạn nghe bằng loa đặt trước mặt, ở mức đặt trong *Cài đặt > Mức nghe*. Có Node After master, nó nghe mỗi phần như khi ra khỏi khâu xử lý của master; không có, nó nghe ở mức của phần đó tại Stage, trước khâu xử lý ấy, và chi tiết của một phần cho biết là trường hợp nào. Nó dùng một mô hình độ to chuẩn (của Moore và Glasberg, mô hình đứng sau ISO 532-2). Độ cao là độ to của mỗi phần như thể không có gì khác đang phát: trong một bản mix đầy đủ, mô hình sẽ nghe gần như mọi phần đều bị phần còn lại che, điều không khớp với những gì người nghe kể lại.

Thay vào đó, những gì che một phần được cho thấy trong chi tiết của nó, với phần bạn chọn hoặc trỏ vào:

- Dưới mỗi dải quãng tám, phần đó cao hơn (+) hay thấp hơn (-) bao nhiêu so với ngưỡng mà phần còn lại của bản mix đặt ra ở đó. Dải được vẽ theo màu của phần khi nó cao hơn từ 3 dB trở lên, nhạt hơn khi ở trong khoảng 3 dB quanh ngưỡng, và màu xám khi nó thấp hơn.
- *Nghe tách*: mức của phần đó cao hơn (+) hay thấp hơn (-) bao nhiêu so với điểm mà người nghe trung bình không còn nhận ra nó trong bản mix. Số này lấy từ một bài kiểm tra nghe đã công bố với 656 người nghe (Hake và cộng sự, 2023). Ở 0 dB, người nghe trung bình vừa đủ nhận ra nó. Mỗi người lệch khỏi mức trung bình vài dB về hai phía, và một phần dưới 0 dB vẫn có thể được nghe như một phần của âm thanh bản mix.
- *Bị che nhiều nhất bởi*: các phần che nó nhiều nhất, cùng tỷ lệ của chúng. Những gì đi cùng phần đó trong bản mix (các micro khác của nó, các bản double của nó, các bus nó đi qua) được nghe cùng với nó và không bao giờ tính là che nó. Một phần có một phần là cùng âm thanh, như một micro khác trên cùng nhạc cụ hay một micro mà tiếng lọt của nó tới được, được đánh dấu "(một phần là cùng âm thanh)", và chỉ phần âm thanh còn lại được tính.

Các giá trị này cần khoảng một giây âm thanh của phần đó để tính, và chúng đi theo nhạc: một phần phát từng đợt được xét ở các đợt đó.

## Bus và return

### Bus

Nếu bạn đặt một Node trên một bus hay group track, hãy đánh dấu nó là bus: bấm vào phần đó, rồi *Bus*. Một bus được để ngoài phép phân tích và vẽ bằng viền, như khi nghe trên track riêng; các phần đi qua nó giữ chỗ riêng của chúng. Nếu bạn để nó là một phần bình thường, các phần đi qua bus đó sẽ bị đọc nhỏ hơn nhiều.

Khi MixDome thấy một phần mà các phần khác giải thích được, nó hỏi phần đó có phải bus không ("Phần này trông như một bus"), với các nút *Đánh dấu là bus* và *Đây là một phần*. Cho tới khi bạn trả lời, phần đó được để ngoài phép phân tích. *Đây là một phần* báo cho MixDome không hỏi về nó nữa.

### Return

Đặt một Node cuối cùng trên mỗi return hiệu ứng, như reverb hay delay, và đánh dấu nó là return: bấm vào phần đó, rồi *Return*. MixDome tính một return là một âm thanh riêng, vì đầu ra của reverb không chỉ là các send của nó được tăng lên, nên âm thanh của return được giải thích và không làm các phần kém chắc. Khi được đánh dấu là return, nó được vẽ bằng viền và liệt kê cùng các bus.

Một return không có Node là âm thanh không thuộc Node nào: con số trên thanh trên cùng thấp hơn, và các phần có thể bị vẽ mờ. Stage thậm chí có thể nhầm reverb là khâu xử lý nó không theo được. Trên một bài hát đã mix có return plate, room và delay, đặt một Node trên mỗi return đưa phần bản mix mà các Node giải thích được lên 99,7 % trở lên.

## Cửa sổ

- *3D*, *Trên* và *Trước* đổi góc nhìn. Kéo chuột trên sân khấu để xoay, và dùng con lăn chuột để lại gần hay ra xa.
- *Tín hiệu* và *Thính giác* chọn độ cao mang nghĩa gì (xem [Thính giác và Tín hiệu](#thính-giác-và-tín-hiệu)).
- *Cài đặt* có năm lựa chọn:
  - *Độ bám* đặt tốc độ các phần bám theo nhạc. Vừa đặt mỗi phần theo nửa giây gần nhất của nó (trái hay phải, và độ rộng) và một giây gần nhất (độ cao và mức). Nhanh dùng một nửa các thời gian đó, Chậm dùng gấp đôi.
  - *Mức nghe*: bạn nghe to đến đâu, cho Thính giác. *Vừa* nghĩa là pink noise ở -20 dBFS trong một kênh phát ra 83 dB SPL từ loa của nó (một mức hiệu chuẩn phòng thu thường dùng); *Nhỏ* thấp hơn 10 dB và *To* cao hơn 10 dB.
  - *Ẩn dưới*: các phần thấp hơn phần to nhất quá số dB này không được vẽ, để tiếng ồn nền và tiếng lọt micro không làm rối sân khấu. Giá trị từ 20 đến 60 dB; mặc định là 40 dB.
  - *Giao diện*: *Tối* (mặc định), *Sáng*, *Thuần Đen*, *Thuần Trắng*, hoặc *Windows*, theo thiết lập tối hay sáng mà Windows đặt cho ứng dụng. Thuần Đen và Thuần Trắng dùng cùng các màu nhấn và màu phần như Tối và Sáng, trên nền đen hoặc trắng.
  - *Ngôn ngữ*: *English* (tiếng Anh), *Tiếng Việt*, hoặc *Windows* (mặc định), theo ngôn ngữ hiển thị của Windows. Trong tiếng Việt, số dùng dấu phẩy thập phân, như 1,38 kHz.
- *Danh sách* hiện hoặc ẩn bảng bên phải (xem [Chi tiết của một phần](#chi-tiết-của-một-phần) và [Danh sách](#danh-sách)).
- *Giới thiệu* cho một bản tóm tắt của trang này. *Hiện chi tiết phân tích*, ở cuối, thêm một dòng dưới thanh trên cùng với các con số của chính phép phân tích, để gửi kèm báo lỗi.

Bốn giao diện, ở cùng một khoảnh khắc của cùng một bài hát:

| Tối | Sáng |
|---|---|
| ![Cửa sổ của Stage với giao diện Tối](docs/images/stage-dark-vi.png) | ![Cửa sổ của Stage với giao diện Sáng](docs/images/stage-light-vi.png) |
| **Thuần Đen** | **Thuần Trắng** |
| ![Cửa sổ của Stage với giao diện Thuần Đen](docs/images/stage-black-vi.png) | ![Cửa sổ của Stage với giao diện Thuần Trắng](docs/images/stage-white-vi.png) |

Bấm vào một phần, trên sân khấu hoặc trong danh sách, để xem các con số của nó, đặt tên hay màu riêng, đánh dấu nó là phần, bus, return hay *After master*, hoặc ẩn nó. Bạn cũng có thể bấm đúp vào một tên trong danh sách để đổi tên.

Mỗi phần bắt đầu với tên và màu của track như DAW đặt. Những gì bạn tự đặt được lưu cùng dự án, trong MixDome Node của phần đó, và trở lại khi bạn mở lại dự án. Lệnh undo của DAW không hoàn tác các thiết lập này. *Cài đặt*, bảng bên phải, thứ tự danh sách và chú giải được giữ cho bạn trên máy tính này, không lưu cùng dự án.

## Khi có gì đó trông không đúng

| Bạn thấy gì | Nên thử gì |
|---|---|
| Mọi phần đều mờ, và thanh trên cùng ghi "Sau khâu xử lý Stage không theo được" | Có gì đó giữa các Node và Stage làm mức thay đổi theo thời gian. Nếu Stage nằm sau compressor, limiter hay tape trên master, hãy dời nó lên đầu master và thêm một Node After master. Một return reverb hay delay không có Node cũng trông như vậy: hãy đặt một Node cuối cùng trên mỗi return và đánh dấu Return. Compressor trên một bus đứng sau Node của các track trong bus thì hiện chưa theo được. |
| Con số vẫn thấp, hoặc "Các Node chỉ giải thích được ... % bản mix" | Có âm thanh không thuộc Node nào: một track hay return không có Node, tiếng ồn, hoặc một hiệu ứng có điều biến. Hãy đặt một Node cuối cùng trên mỗi track và return có phát. Ngay sau khi Stage khởi động, hãy chờ một chút: hai phần nghe gần giống nhau bắt đầu cùng lúc có thể mất 20 giây hoặc hơn. |
| Các phần đi qua một bus bị đọc nhỏ hơn nhiều | Node trên bus chưa được đánh dấu là bus. Bấm vào nó và chọn *Bus*. |
| Một phần hỏi "Phần này trông như một bus" hoặc "Phần này chứa cả bản mix" | Hãy trả lời. Cho tới khi bạn trả lời, nó được để ngoài phép phân tích. |
| Hai phần mờ và một phần ghi "Chung âm thanh với" phần kia | Chúng nghe gần như giống hệt, như một bản double. Mức của hai phần cộng lại là đúng; cách chia giữa chúng thì kém chắc hơn. |
| Một phần không có trên sân khấu | Xem trong danh sách: có thể nó thấp hơn phần to nhất quá mức *Ẩn dưới* (hãy tăng thiết lập này), đang im lặng, chưa nghe thấy, hoặc bạn đã ẩn nó. |
| Mọi phần đều đánh dấu "riêng" | DAW đang phát ở tốc độ khác bình thường, hoặc MixDome chưa nghe được một giây của các phần. |
| Cửa sổ ghi "Đang chờ Stage…" | Không có MixDome Stage nào đang chạy trong phiên này. Hãy đặt một Stage trên master. |
| Cửa sổ báo không khởi động được WebView2 | Cài WebView2 Runtime của Microsoft (xem [Bạn cần gì](#bạn-cần-gì)). |
| Trong Cubase, một Node đã bypass vẫn còn trên sân khấu | Cubase vẫn gọi plug-in đã bypass. Hãy tắt (deactivate) Node thay vì bypass (xem [Host](#host)). |

## Một Stage cho mỗi phiên

Một phiên DAW có một sân khấu. Một MixDome Stage thứ hai, chẳng hạn trong một tab dự án thứ hai, cho âm thanh đi qua và hiện sân khấu của Stage thứ nhất. Một phiên chứa được tối đa 512 Node.

## Host

Phiên bản 0.0.2 và 0.0.2.5 đã được thử trong REAPER 7.86 trên Windows 11. Phiên bản 0.0.1 đã được thử trong REAPER 7.85 và 7.86, Cubase LE 15 và Fender Studio Pro 8; ở 0.0.2 các plug-in làm việc với host giống như ở 0.0.1, và các ghi chú dưới đây lấy từ những lần thử đó.

| Host | Phiên bản | Ghi chú |
|---|---|---|
| REAPER | 7.85 và 7.86 | Plug-in bị bypass hoàn toàn không được gọi. Phần của một Node bị bypass sẽ im lặng, và một Stage bị bypass làm sân khấu dừng lại. |
| Cubase | LE 15 | Plug-in bị bypass vẫn được gọi, nên một Node bị bypass vẫn đo và vẫn ở trên sân khấu. Để gỡ nó ra, hãy tắt nó (Alt-click vào nút bypass). Nút mute của track tác động sau các hiệu ứng, nên Node trên một track bị mute vẫn nghe track đó trong khi bản mix thì không; khi đó MixDome không thấy dấu vết nào của phần đó trong bản mix và không cho nó mức nào. |
| Fender Studio Pro | 8 | Plug-in bị bypass không được gọi, như trong REAPER. Khi mở một bài hát, Studio Pro đôi khi nạp mọi plug-in hai lần rồi dùng bộ thứ hai. MixDome đi theo bộ đang dùng, nên mỗi phần giữ nguyên danh tính và thiết lập. Khi bạn đóng một bài hát như vậy, Studio Pro có thể hỏi hai lần có lưu không. |

## Tài nguyên dùng

- Một Node dùng khoảng 0,04 % một lõi xử lý ở 48 kHz (0,08 % ở 96 kHz), và gần như không gì khi phiên không có Stage.
- Phép phân tích của Stage chạy trên luồng riêng, không bao giờ trên luồng âm thanh, và ở mức ưu tiên dưới bình thường, để trên một máy đang bận thì hình ảnh chậm lại, chứ không bao giờ là âm thanh. Nó dùng khoảng 4,4 % một lõi với 64 phần, 10,5 % với 128 và 30 % với 256; thêm khoảng 0,4 % khi có Node After master ở 64 phần (0,7 % ở 128); và thêm khoảng 0,3 % trong lúc bạn chọn hoặc trỏ vào một phần (đo trên AMD Ryzen 7 5700X3D). Nó giữ khoảng 16 MB bộ nhớ với 64 phần, 40 MB với 128 và 117 MB với 256, và gần như không chạy gì khi DAW dừng.
- Mỗi phiên DAW giữ trước 65,3 MB bộ nhớ cho đường nối giữa các Node và Stage. Windows chỉ cấp phát bộ nhớ cho các Node đang dùng, khoảng 127 KB mỗi Node. Khi cửa sổ của Stage mở, nó chạy trong các tiến trình riêng của Microsoft Edge WebView2; khi đóng thì không chạy gì cho nó.

## Quyền riêng tư

MixDome không gửi gì đi đâu cả, và trang của Stage không nạp gì từ bên ngoài plug-in. Nó không ghi gì lên đĩa ngoài những gì DAW lưu cùng dự án của bạn và dữ liệu riêng của cửa sổ trong `%LOCALAPPDATA%\MixDome`.

## Gỡ cài đặt

Mở *Settings > Apps > Installed apps* của Windows, tìm MixDome và chọn *Uninstall*. Trình gỡ hỏi có xoá cả dữ liệu của cửa sổ trong `%LOCALAPPDATA%\MixDome` không. Nó chỉ thấy dữ liệu của tài khoản mà nó chạy dưới tên: nếu Windows hỏi mật khẩu của một tài khoản khác để chạy nó, dữ liệu của bạn vẫn còn, và bạn có thể tự xoá thư mục đó.

Nếu bạn chép plug-in từ tệp zip, hãy xoá `MixDome.vst3` khỏi `C:\Program Files\Common Files\VST3`.

Các dự án đã lưu với MixDome vẫn mở được khi không có nó. DAW sẽ báo thiếu plug-in, và âm thanh không đổi.

## Giới hạn đã biết

- MixDome không bao giờ điều khiển bản mix: nó không điều khiển fader, pan hay bất cứ thứ gì khác.
- Mức không phải là khoảng cách. Những gì làm một phần nghe gần hay xa, như reverb hay độ bật (attack) của nó, không được đo.
- Chỉ stereo: âm thanh vòm không được vẽ.
- Hiện chỉ có Windows và VST3: chưa có macOS, AU, AAX hay CLAP.
- Hai Node mang tín hiệu gần như giống nhau, như một take double hay hai micro trên cùng một nguồn, chia đúng tổng mức của chúng nhưng không chia đúng phần của từng Node.
- Hai phần nghe gần giống nhau bắt đầu cùng lúc, như hai phần piano trong đoạn intro, có thể mất 20 giây hoặc hơn để được tính ra sau khi Stage khởi động. Trong lúc đó con số trên thanh trên cùng thấp và các phần được vẽ mờ.
- Những khâu xử lý sau các Node làm mức thay đổi theo thời gian thì không theo được: các phần được vẽ mờ, là chưa chắc. Trên master, hãy giữ Stage trước khâu đó và thêm một Node After master. Compressor trên một bus đứng sau Node của các track trong bus thì hiện chưa theo được.
- Một return reverb hay delay không có Node có thể bị nhầm là khâu xử lý Stage không theo được. Dù là trường hợp nào, các phần đều được vẽ mờ; một Node trên mỗi return, đánh dấu Return, sẽ tránh được điều này.
- Có Node After master, sân khấu hiện trễ một chút, bằng độ trễ của khâu xử lý trên master (khoảng một phần ba giây trong REAPER sau một chuỗi mastering).
- Sau khi Stage được dời ra sau một khâu xử lý rồi dời về, các phần còn mờ trong khoảng 40 giây phát.
- Với 256 phần, một lần kéo fader trong nửa phút đầu sau khi Stage khởi động có thể mất khoảng 13 giây để theo kịp.
- Khi không có Node After master, Thính giác làm việc với mức tại Stage, trước xử lý master. Nếu một limiter ở đó tăng mức, hãy đặt *Mức nghe* cho khớp với những gì bạn thực sự nghe, hoặc thêm Node After master.
- Thính giác giả định loa đặt trước mặt bạn và thính lực bình thường. Nó không mô hình hoá việc pan giúp nghe tách một phần ra dễ hơn, hay việc bạn quen bản nhạc đến đâu.
- Mức nghe tách lấy từ một bài kiểm tra với giọng hát chính, guitar, bass và piano. Với trống và hiệu ứng, đó là cùng mô hình, không phải một con số đã được kiểm chứng.

## Hỗ trợ và góp ý

Mở một issue trên [trang GitHub của MixDome](https://github.com/VerkCoding/MixDome/issues). Hãy ghi kèm DAW và phiên bản của nó, phiên bản Windows, và bạn đã làm gì, thấy gì. Một ảnh chụp cửa sổ sẽ giúp ích, với *Giới thiệu > Hiện chi tiết phân tích* được bật nếu các con số trông không đúng. Bạn có thể viết bằng tiếng Việt hoặc tiếng Anh.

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

Để tự build MixDome hoặc góp phần làm nó, xem [CONTRIBUTING.md](CONTRIBUTING.md). Cách nó hoạt động có trong [DESIGN.md](DESIGN.md), và những gì sắp tới có trong [ROADMAP.md](ROADMAP.md).
