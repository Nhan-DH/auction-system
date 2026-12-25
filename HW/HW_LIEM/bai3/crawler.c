#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <curl/curl.h>
#include <libxml/HTMLparser.h>
#include <libxml/xpath.h>
#include <libxml/uri.h>
#include "crawler.h"
/**
 * Thứ tự thực hiện 
 * B1: gửi yêu cầu HTTPS và nhận HTML vào bộ nhớ
 * B2: biến chuỗi HTML thành cây để truy vấn
 * B3: chọn ra link, text, video bằng XPath, cộng thêm quét videoId cho Youtube
 * B4: sắp xếp, bỏ dòng trùng, ghi ra file
 */

/**
 * List là một mảng các chuỗi có thể giãn ra (các chuỗi ở đây là links, texts, videos)
 * v trỏ tới mảng các chuỗi
 * n là số chuỗi đang có
 */
typedef struct { char **v; int n; } List; 

static char *html; // vùng nhớ chưa toàn bộ trang tải về
static size_t html_len; // số byte hiện có

/**
* @brief Hàm callback của libcurl để gom dữ liệu HTML tải về vào bộ đệm toàn cục.
*
* libcurl gọi hàm này mỗi khi nhận được một mẩu dữ liệu mới từ trang web.
* Hàm mở rộng bộ đệm động `html`, nối thêm `size * cnt` byte vừa nhận và
* kết thúc chuỗi bằng ký tự `'\0'`.
*
* @param[in]  p       Con trỏ tới mẩu dữ liệu vừa nhận.
* @param[in]  size    Kích thước (byte) của mỗi phần tử dữ liệu.
* @param[in]  cnt     Số lượng phần tử dữ liệu trong mẩu hiện tại.
* @param[in]  unused  Con trỏ dữ liệu người dùng (không sử dụng).
*
* @return Số byte đã xử lý (`size * cnt`) nếu thành công, hoặc `0` nếu cấp phát bộ nhớ thất bại.
*/
static size_t on_data(void *p, size_t size, size_t cnt, void *unused) {
    size_t n = size * cnt;
    char *tmp = realloc(html, html_len + n + 1); // mở rộng buffer để chứa thêm n byte, phải dùng biến tạm do sợ realloc fail
    (void)unused;
    if (!tmp) return 0; // lỗi thì return 0
    html = tmp; //cập nhật con trỏ html, làm cho nó trỏ tới vùng nhớ mới
    memcpy(html + html_len, p, n); //chép mẩu mới vào cuối phần dữ liệu cũ
    html[html_len += n] = 0; //tăng độ dài và thêm kĩ tự kết thúc
    return n;
}

/**
* @brief Thêm một bản sao chuỗi vào danh sách động `List`.
*
* Hàm bỏ qua nếu chuỗi đầu vào rỗng hoặc không thể cấp phát thêm vùng nhớ.
* Chuỗi hợp lệ được nhân bản bằng `strdup()` để không phụ thuộc vòng đời bộ nhớ
* của libxml2.
*
* @param[in,out]  l  Con trỏ tới danh sách `List` cần bổ sung phần tử.
* @param[in]      s  Chuỗi cần thêm vào danh sách.
*/
static void add(List *l, const char *s) {
    char **tmp;
    // nếu chuỗi rỗng hoặc cấp thêm chỗ cho một con trỏ lỗi thì return
    if (!*s || !(tmp = realloc(l->v, (l->n + 1) * sizeof(char *)))) return;
    l->v = tmp;
    l->v[l->n++] = strdup(s); //tạo bản sao của chuỗi (vì chuỗi gốc thuộc về libxml2 và sẽ bị giải phóng ngay sau đó)
}

/**
* @brief Hàm so sánh hai chuỗi không phân biệt chữ hoa/thường dùng cho `qsort()`.
*
* So sánh hai phần tử kiểu `char *` thông qua `strcasecmp()` để sắp xếp
* mảng chuỗi theo thứ tự chữ cái.
*
* @param[in]  a  Con trỏ tới phần tử chuỗi thứ nhất (`char **`).
* @param[in]  b  Con trỏ tới phần tử chuỗi thứ hai (`char **`).
*
* @return Giá trị nguyên âm nếu `*a < *b`, `0` nếu bằng nhau, hoặc dương nếu `*a > *b`.
*/
static int cmp(const void *a, const void *b) { return strcasecmp(*(char **)a, *(char **)b); }

/**
* @brief Thực thi biểu thức XPath trên cây HTML và thu thập kết quả vào danh sách.
*
* Hàm duyệt từng nút khớp XPath, lấy nội dung bằng `xmlNodeGetContent()`, làm sạch
* ký tự xuống dòng/tab và khoảng trắng đầu cuối rồi thêm vào danh sách `l`.
* Với chế độ `'u'`, các đường dẫn tương đối được chuyển thành URL đầy đủ dựa trên `base`
* (ví dụ `/watch?v=abc` với base `https://www.youtube.com/` thành `https://www.youtube.com/watch?v=abc`).
*
* @param[in]      ctx    Ngữ cảnh XPath gắn với tài liệu HTML hiện tại.
* @param[in]      xpath  Biểu thức XPath cần truy vấn.
* @param[in,out]  l      Con trỏ tới danh sách `List` nhận các kết quả thu thập được.
* @param[in]      base   URL gốc dùng để chuẩn hóa liên kết tương đối khi `mode == 'u'`.
* @param[in]      mode   Chế độ xử lý (`'u'`: chuẩn hóa URL tuyệt đối, `'t'`: giữ nguyên văn bản).
*/
static void collect(xmlXPathContextPtr ctx, const char *xpath, List *l, const char *base, char mode) {
    xmlXPathObjectPtr r = xmlXPathEvalExpression((const xmlChar *)xpath, ctx);
    int i;
    if (!r) return;
    for (i = 0; r->nodesetval && i < r->nodesetval->nodeNr; i++) {
        xmlChar *s = xmlNodeGetContent(r->nodesetval->nodeTab[i]), *abs = NULL;
        char *p = (char *)s, *q;
        if (!s) continue;
        if (mode == 'u') p = (char *)(abs = xmlBuildURI(s, (const xmlChar *)base));

        //làm sạch chuỗi
        for (q = p ? p : ""; *q; q++) if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
        p = p ? p : "";
        while (*p == ' ') p++;
        for (q = p + strlen(p); q > p && q[-1] == ' '; ) *--q = 0;
        add(l, p);
        xmlFree(s); if (abs) xmlFree(abs);
    }
    xmlXPathFreeObject(r);
}

/**
* @brief Sắp xếp, lọc trùng, ghi danh sách chuỗi ra tệp CSV và giải phóng bộ nhớ.
*
* Hàm sắp xếp mảng chuỗi trong `l` bằng `qsort()`, ghi dòng tiêu đề `head`,
* sau đó ghi từng dòng không trùng lặp trong cặp dấu ngoặc kép (nhân đôi dấu `"` nếu có),
* in số dòng đã lưu và giải phóng toàn bộ bộ nhớ đã cấp phát cho `l`.
*
* @param[in]      file  Đường dẫn/tên tệp CSV đầu ra.
* @param[in]      head  Tiêu đề cột ở dòng đầu tiên của tệp CSV.
* @param[in,out]  l     Con trỏ tới danh sách `List` chứa dữ liệu cần lưu và giải phóng.
*/
static void save(const char *file, const char *head, List *l) {
    FILE *f = fopen(file, "w");
    int i, rows = 0;
    char *p;
    if (!f) { perror(file); return; }

    // sắp xếp mảng con trỏ theo thứ tự chữ cái, rồi ghi dòng tiêu đề (link, text, video)
    qsort(l->v, l->n, sizeof(char *), cmp);
    fprintf(f, "%s\n", head);


    for (i = 0; i < l->n; i++) {
        //bỏ dòng trùng
        if (i == 0 || strcmp(l->v[i], l->v[i - 1]) != 0) {

            //ghi 1 dòng csv
            fputc('"', f);
            for (p = l->v[i]; *p; p++) { if (*p == '"') fputc('"', f); fputc(*p, f); }
            fputs("\"\n", f);
            rows++;
        }
    }
    fclose(f);
    printf("Saved %d rows -> %s\n", rows, file);
    for (i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
}

/**
* @brief Tải trang HTTPS của tên miền, bóc tách dữ liệu HTML và xuất ra các tệp CSV.
*
* Hàm dùng libcurl gửi yêu cầu tới `https://<domain>` (theo dõi chuyển hướng,
* ghi nhận URL hiệu lực cuối cùng), phân tích HTML thành cây DOM bằng libxml2,
* truy vấn XPath để thu thập liên kết, văn bản và video, sau đó lưu lần lượt ra
* `links.csv`, `texts.csv` và `videos.csv`.
*
* @param[in]  domain  Chuỗi tên miền cần thu thập dữ liệu.
*/
void crawl_domain(const char *domain) {
    char url[512], base[2048] = "", *eff = NULL, *p;
    List links = {0}, texts = {0}, videos = {0};
    CURL *c = curl_easy_init(); // tạo 1 phiên tải
    CURLcode rc; // kết quả
    htmlDocPtr doc; // cây html
    xmlXPathContextPtr ctx; 

    if (!c) return;
    snprintf(url, sizeof url, "https://%s", domain); // ghép địa chỉ, luôn là https

    // thực hiện 1 yêu cầu https bằng libcurl để tải trang web, nội dung nhận được lưu vào on_data
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0");
    curl_easy_setopt(c, CURLOPT_COOKIE, "CONSENT=YES+1;"); /* bo qua trang dong y cookie cua YouTube */
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);

    // tải trang, ghi nhớ URL cuối cùng để xử lý các link tương đối, rồi dọn dẹp tài nguyên
    rc = curl_easy_perform(c);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff);
        snprintf(base, sizeof base, "%s", eff ? eff : url);
    }
    curl_easy_cleanup(c);
    if (rc != CURLE_OK || !html) { printf("Cannot download %s: %s\n", url, curl_easy_strerror(rc)); return; }

    //đọc html từ bộ nhớ thành cây
    doc = htmlReadMemory(html, (int)html_len, base, NULL, HTML_PARSE_RECOVER | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING);
    if (!doc) return;

    //lấy dữ liệu
    ctx = xmlXPathNewContext(doc);

    //link: lấy href của các thẻ a 
    //text: lấy các đoạn trong <body>, trừ nội dung bên trong <script><type><noscript>
    //video: lấy các URL từ video, nguồn video, iframe và các link dạng watch, short
    // ví dụ: <body><h1>Xin chào</h1><a href="/b.html">B page</a><video src="/v1.mp4"></video></body>
    collect(ctx, "//a/@href", &links, base, 'u');
    collect(ctx, "//body//text()[not(ancestor::script or ancestor::style or ancestor::noscript)]", &texts, base, 't');
    collect(ctx, "//video/@src | //video/source/@src | //iframe/@src | "
                 "//a/@href[contains(., 'watch?v=') or contains(., '/shorts/')]", &videos, base, 'u');
    
    xmlXPathFreeContext(ctx);
    xmlFreeDoc(doc);
    free(html); html = NULL; html_len = 0;

    save("links.csv", "link", &links);
    save("texts.csv", "text", &texts);
    save("videos.csv", "video", &videos);
}
