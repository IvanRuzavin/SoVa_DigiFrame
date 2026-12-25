/* Optional Telegram Bot API command adapter for the 64x64 DigiFrame.
 * Needs ESP-AT firmware whose TLS can reach api.telegram.org (an upgraded
 * WiFi ESP Click). Enabled with CONFIG_DIGIFRAME_TELEGRAM.
 * The bot token is a secret; NEVER print paths or credentials to the log.
 */
#if defined(CONFIG_DIGIFRAME_TELEGRAM) || defined(TELEGRAM_CONTROL_TEST)
#include "app_config.h"
#include "telegram_control.h"
#include "digiframe64.h"
#include "esp_at_net.h"
#include "utf8_text.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TG_MAX_TOKENS 180U
#define TG_JSON_CAP  2600U
#define TG_HOST "api.telegram.org"

typedef struct { int start, end, next; char kind; } token_t;
typedef struct {
    const char *src;
    int pos, count;
    token_t *tok;
} parser_t;

static token_t tokens[TG_MAX_TOKENS];
static char response_json[TG_JSON_CAP];
static int64_t update_offset = 0;
/* Chat ID of the last authorized sender, so the reply goes back to them. */
static char last_chat[24];

/* allowed may hold one ID or several separated by commas, e.g.
 * "123456789,987654321". Exact match only; spaces around IDs are ignored. */
static bool chat_in_list(const char *id, const char *allowed)
{
    size_t n = strlen(id);
    const char *p = allowed;
    while (*p) {
        const char *start, *end;
        while (*p == ' ' || *p == ',') ++p;
        start = p;
        while (*p && *p != ',') ++p;
        end = p;
        while (end > start && end[-1] == ' ') --end;
        if ((size_t)(end - start) == n && n && memcmp(start, id, n) == 0)
            return true;
    }
    return false;
}
volatile uint32_t telegram_updates_accepted = 0;
volatile uint32_t telegram_updates_ignored = 0;
volatile uint32_t telegram_poll_failures = 0;

static void ws(parser_t *p)
{
    while (p->src[p->pos] == ' ' || p->src[p->pos] == '\t' ||
           p->src[p->pos] == '\r' || p->src[p->pos] == '\n') ++p->pos;
}
static bool hex_digit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}
static bool parse_json(parser_t *p, int depth)
{
    int idx;
    char c;
    if (depth > 14 || p->count >= (int)TG_MAX_TOKENS) return false;
    ws(p);
    idx = p->count++;
    p->tok[idx].start = p->pos;
    c = p->src[p->pos];
    if (c == '\0') return false;
    p->tok[idx].kind = c;
    if (c == '"') {
        ++p->pos;
        for (;;) {
            unsigned char ch = (unsigned char)p->src[p->pos++];
            int j;
            if (!ch) return false;
            if (ch == '"') break;
            if (ch < 32U) return false;
            if (ch != '\\') continue;
            ch = (unsigned char)p->src[p->pos++];
            if (!ch) return false;
            if (ch == 'u') {
                for (j=0;j<4;++j)
                    if (!hex_digit(p->src[p->pos++])) return false;
            } else if (!strchr("\\\"/bfnrt",(int)ch)) return false;
        }
    } else if (c == '{' || c == '[') {
        char last = (c == '{') ? '}' : ']';
        ++p->pos;
        ws(p);
        if (p->src[p->pos] != last) {
            for (;;) {
                if (c == '{') {
                    ws(p);
                    if (p->src[p->pos] != '"' || !parse_json(p,depth+1)) return false;
                    ws(p);
                    if (p->src[p->pos++] != ':') return false;
                }
                if (!parse_json(p,depth+1)) return false;
                ws(p);
                if (p->src[p->pos] != ',') break;
                ++p->pos;
            }
        }
        if (p->src[p->pos++] != last) return false;
    } else {
        /* Primitive: number, true, false, null. */
        int begin=p->pos;
        while (p->src[p->pos] && p->src[p->pos] != ',' &&
               p->src[p->pos] != '}' && p->src[p->pos] != ']' &&
               p->src[p->pos] != ' ' && p->src[p->pos] != '\n' &&
               p->src[p->pos] != '\r') ++p->pos;
        if (p->pos == begin) return false;
        p->tok[idx].kind = 'p';
    }
    p->tok[idx].end = p->pos;
    p->tok[idx].next = p->count;
    return true;
}
static bool equals(parser_t *p, int i, const char *name)
{
    int n=(int)strlen(name);
    return i >= 0 && i < p->count && p->tok[i].kind=='"' &&
           p->tok[i].end-p->tok[i].start == n+2 &&
           memcmp(p->src+p->tok[i].start+1,name,(size_t)n)==0;
}
static int property(parser_t *p, int obj, const char *key)
{
    int i;
    if (obj < 0 || p->tok[obj].kind != '{') return -1;
    i=obj+1;
    while (i<p->tok[obj].next) {
        int val=i+1;
        if (val>=p->tok[obj].next) return -1;
        if (equals(p,i,key)) return val;
        if (p->tok[val].next <= val) return -1;
        i=p->tok[val].next;
    }
    return -1;
}
static bool raw_value(parser_t *p, int id, char *out, size_t cap)
{
    size_t n;
    if (id<0 || p->tok[id].kind!='p' || !cap) return false;
    n=(size_t)(p->tok[id].end-p->tok[id].start);
    if (n>=cap) return false;
    memcpy(out,p->src+p->tok[id].start,n);
    out[n]=0;
    return true;
}
static bool json_string(parser_t *p, int id, char *out, size_t cap)
{
    int pos,end;
    size_t used=0;
    if (id<0 || p->tok[id].kind!='"' || !cap) return false;
    pos=p->tok[id].start+1;
    end=p->tok[id].end-1;
    while (pos<end) {
        char c=p->src[pos++];
        if (c=='\\') {
            c=p->src[pos++];
            if (c=='u') {
                const char *q=p->src+pos;
                uint32_t cp;
                char buf[4];
                size_t len;
                if (!utf8_json_unicode(&q,&cp)) return false;
                pos=(int)(q-p->src);
                len=utf8_put(cp,buf);
                if (used+len >=cap) return false;
                memcpy(out+used,buf,len);
                used+=len;
                continue;
            } else if (c=='n' || c=='r' || c=='t') c=' ';
        }
        if (used+1U >=cap) return false;
        out[used++]=c;
    }
    out[used]=0;
    return true;
}

tg_update_result_t telegram_decode_update(const char *json,
    const char *allowed_chat_id, int64_t *next_offset,
    char *command, size_t command_capacity)
{
    parser_t p;
    int result, first, id, msg, chat, chatid, text_id;
    char id_buf[32], owner_buf[32];
    char *end;
    long long n;
    if (command && command_capacity) command[0]=0;
    if (!json || !allowed_chat_id || !next_offset || !command || !command_capacity)
        return TG_UPDATE_INVALID;
    p.src=json;p.pos=0;p.count=0;p.tok=tokens;
    if (!parse_json(&p,0)) return TG_UPDATE_INVALID;
    ws(&p);
    if (p.src[p.pos] || p.tok[0].kind!='{') return TG_UPDATE_INVALID;
    id=property(&p,0,"ok");
    if (id<0 || p.tok[id].kind!='p' ||
        p.tok[id].end-p.tok[id].start!=4 ||
        memcmp(p.src+p.tok[id].start,"true",4)!=0)
        return TG_UPDATE_INVALID;
    result=property(&p,0,"result");
    if (result<0 || p.tok[result].kind!='[') return TG_UPDATE_INVALID;
    if (p.tok[result].next==result+1) return TG_UPDATE_NONE;
    first=result+1;
    if (p.tok[first].kind!='{') return TG_UPDATE_INVALID;
    id=property(&p,first,"update_id");
    if (!raw_value(&p,id,id_buf,sizeof(id_buf))) return TG_UPDATE_INVALID;
    n=strtoll(id_buf,&end,10);
    if (*end || n<0 || n==9223372036854775807LL) return TG_UPDATE_INVALID;
    *next_offset=(int64_t)n+1;
    msg=property(&p,first,"message");
    chat=property(&p,msg,"chat");
    chatid=property(&p,chat,"id");
    text_id=property(&p,msg,"text");
    if (!raw_value(&p,chatid,owner_buf,sizeof(owner_buf)) ||
        !chat_in_list(owner_buf,allowed_chat_id) || text_id<0)
        return TG_UPDATE_IGNORED;
    if (strlen(owner_buf) < sizeof(last_chat)) strcpy(last_chat,owner_buf);
    if (!json_string(&p,text_id,command,command_capacity))
        return TG_UPDATE_IGNORED;
    return TG_UPDATE_AUTHORIZED;
}

static void reply_set(char *dst, size_t cap, const char *txt)
{
    if (dst && cap) snprintf(dst,cap,"%s",txt);
}
static bool mode_set(df64_mode_t mode, const char *label,
                     char *reply, size_t reply_cap)
{
    df64_set_mode(mode);
    reply_set(reply,reply_cap,label);
    return true;
}
static bool mode_from_name(const char *name, df64_mode_t *mode)
{
    static const char *names[]={"clock","weather","air","message","birthday","picture","geometry"};
    int i;
    if (strlen(name)==1U && name[0]>='0' && name[0]<='6') {
        *mode=(df64_mode_t)(name[0]-'0');
        return true;
    }
    for (i=0;i<7;++i) if (strcmp(name,names[i])==0) {
        *mode=(df64_mode_t)i;
        return true;
    }
    return false;
}
/* "heart", "owls", ... or its number; empty = the next picture. */
static bool picture_from_name(const char *name, df64_picture_t *picture)
{
    int i;
    if (!*name) {
        *picture=(df64_picture_t)(((int)df64_get_picture()+1)%DF64_PICTURE_COUNT);
        return true;
    }
    if (strlen(name)==1U && name[0]>='0' && name[0]<'0'+DF64_PICTURE_COUNT) {
        *picture=(df64_picture_t)(name[0]-'0');
        return true;
    }
    for (i=0;i<DF64_PICTURE_COUNT;++i)
        if (strcmp(name,df64_picture_name((df64_picture_t)i))==0) {
            *picture=(df64_picture_t)i;
            return true;
        }
    return false;
}
static bool picture_set(df64_picture_t picture, char *reply, size_t reply_cap)
{
    char result[48];
    df64_set_picture(picture);
    df64_set_mode(DF64_PICTURE);
    (void)snprintf(result,sizeof(result),"Picture: %s",df64_picture_name(picture));
    reply_set(reply,reply_cap,result);
    return true;
}
bool telegram_apply_command(const char *command, char *reply, size_t reply_cap)
{
    char cmd[32];
    size_t n=0;
    const char *s=command;
    df64_mode_t mode;
    df64_picture_t picture;
    if (!s) return false;
    while (*s==' ') ++s;
    while (*s && *s!=' ' && n+1U<sizeof(cmd)) cmd[n++]=*s++;
    cmd[n]=0;
    /* Telegram commands sent as /clock@YourBot are also accepted. */
    {char *at=strchr(cmd,'@');if(at)*at=0;}
    while (*s==' ') ++s;
    if (strcmp(cmd,"/clock")==0) return mode_set(DF64_CLOCK,"Clock mode",reply,reply_cap);
    if (strcmp(cmd,"/weather")==0) return mode_set(DF64_WEATHER,"Weather mode",reply,reply_cap);
    if (strcmp(cmd,"/air")==0) return mode_set(DF64_AIR,"Air quality mode",reply,reply_cap);
    if (strcmp(cmd,"/birthday")==0) return mode_set(DF64_CELEBRATION,"Birthday mode",reply,reply_cap);
    if (strcmp(cmd,"/heart")==0) return picture_set(DF64_PIC_HEART,reply,reply_cap);
    if (strcmp(cmd,"/picture")==0) {
        if (picture_from_name(s,&picture)) return picture_set(picture,reply,reply_cap);
        reply_set(reply,reply_cap,"Usage: /picture heart|owls|flowers|rainbow|stars");
        return false;
    }
    if (strcmp(cmd,"/geometry")==0) return mode_set(DF64_GEOMETRY,"Panel geometry mode",reply,reply_cap);
    if (strcmp(cmd,"/message")==0) {
        if (!*s) {reply_set(reply,reply_cap,"Usage: /message YOUR TEXT");return false;}
        df64_set_message(s);
        return mode_set(DF64_MESSAGE,"Message mode",reply,reply_cap);
    }
    if (strcmp(cmd,"/brightness")==0) {
        char *end;
        unsigned long value;
        char result[64];
        if (strcmp(s,"auto")==0) {
            df64_set_brightness_percent((uint8_t)DF64_BRIGHTNESS_PERCENT);
        } else {
            if (!*s || *s=='-' || *s=='+') goto bad_brightness;
            value = strtoul(s,&end,10);
            while (*end==' ') ++end;
            if (end==s || *end || value>100UL) goto bad_brightness;
            df64_set_brightness_percent((uint8_t)value);
        }
        (void)snprintf(result,sizeof(result),"Brightness %u%% (FT900 %u)",
                       (unsigned int)df64_get_brightness_percent(),
                       (unsigned int)df64_get_brightness_level());
        reply_set(reply,reply_cap,result);
        return true;
    bad_brightness:
        reply_set(reply,reply_cap,"Usage: /brightness 0..100 or /brightness auto");
        return false;
    }
    if (strcmp(cmd,"/mode")==0 && mode_from_name(s,&mode))
        return mode_set(mode,"Mode changed",reply,reply_cap);
    if (strcmp(cmd,"/help")==0 || strcmp(cmd,"/start")==0) {
        reply_set(reply,reply_cap,"/clock /weather /air /birthday /picture NAME /heart /message TEXT /mode 0..6 /brightness 0..100");
        return true;
    }
    reply_set(reply,reply_cap,"Unknown command. Try /help");
    return false;
}

/* Percent-encode a short Telegram confirmation as a query string parameter. */
static bool send_reply(const char *token,const char *chat,const char *msg)
{
    char path[390], body[240];
    size_t n;
    int c;
    n=(size_t)snprintf(path,sizeof(path),"/bot%s/sendMessage?chat_id=%s&text=",token,chat);
    if(n>=sizeof(path)) return false;
    while (*msg) {
        unsigned char ch=(unsigned char)*msg++;
        if (isalnum(ch) || ch=='-' || ch=='_') {
            if(n+1U>=sizeof(path))return false;
            path[n++]=(char)ch;
        } else {
            if(n+3U>=sizeof(path))return false;
            (void)snprintf(path+n,4,"%%%02X",ch);n+=3U;
        }
    }
    path[n]=0;
    return esp_at_get_https(TG_HOST,path,body,sizeof(body),&c);
}
static bool token_ok(const char *s)
{
    size_t n=0;
    if(!s || !*s)return false;
    while(*s) {
        if(!isalnum((unsigned char)*s) && *s!=':' && *s!='_' && *s!='-')return false;
        ++s;
        if(++n>85U)return false;
    }
    return true;
}
/* One or more numeric chat IDs, comma separated (spaces allowed). */
static bool chat_ok(const char *s)
{
    unsigned int ids=0;
    if(!s || !*s)return false;
    while(*s) {
        size_t n=0;
        while(*s==' ')++s;
        if(*s=='-')++s;
        while(isdigit((unsigned char)*s)) {++s; if(++n>20U)return false;}
        if(n==0U)return false;
        ++ids;
        while(*s==' ')++s;
        if(*s==',') {++s; if(!*s)return false;}
        else if(*s) return false;
    }
    return ids>0U && ids<=8U;
}
bool telegram_poll_once(const char *bot_token,const char *allowed_chat_id)
{
    /* "/message " and 64 characters of up to 4 bytes, with room to spare:
     * a longer text is cut by the display, not lost. */
    static char cmd[1024];
    char path[200],reply[130];
    int http_status=0;
    int64_t next=0;
    tg_update_result_t kind;
    if (!token_ok(bot_token) || !chat_ok(allowed_chat_id)) return false;
    last_chat[0]=0;
    if (snprintf(path,sizeof(path),"/bot%s/getUpdates?offset=%lld&limit=1&timeout=0",
                 bot_token,(long long)update_offset) >= (int)sizeof(path)) return false;
    if (!esp_at_get_https(TG_HOST,path,response_json,sizeof(response_json),&http_status)) {
        ++telegram_poll_failures;
        return false;
    }
    kind=telegram_decode_update(response_json,allowed_chat_id,&next,cmd,sizeof(cmd));
    if(kind==TG_UPDATE_INVALID) {++telegram_poll_failures;return false;}
    if(kind==TG_UPDATE_NONE) return true;
    update_offset=next;
    if(kind==TG_UPDATE_IGNORED) {++telegram_updates_ignored;return true;}
    if (telegram_apply_command(cmd,reply,sizeof(reply))) {
        ++telegram_updates_accepted;
    } else {
        ++telegram_updates_ignored;
    }
    /* A reply is a convenience. Successful mode changes must not depend on
     * whether Telegram sendMessage also succeeds. */
    if (last_chat[0]) (void)send_reply(bot_token,last_chat,reply);
    return true;
}
#endif /* CONFIG_DIGIFRAME_TELEGRAM || TELEGRAM_CONTROL_TEST */