/*
 * Web's document (the DOM) and its JavaScript (webdom.c).
 *
 * A page with scripts is turned into a tree of nodes; the scripts run
 * against it, and whenever they change it the tree is written back out as
 * HTML (every element tagged with data-mx="its number") for Web's layout.
 */
#ifndef WEBDOM_H
#define WEBDOM_H

/* Start a page: parse the HTML. Returns 1 if it has scripts to run. */
int dom_start(const char *html, const char *url);
void dom_stop(void);                    /* leaving the page */
int dom_active(void);

/* Scripts to fetch from the internet, one at a time: the next address,
   or 0 when all are here. */
const char *dom_next_script_url(void);
void dom_script_arrived(const char *text, int length);  /* length < 0: failed */

/* All scripts are here: run them, then "DOMContentLoaded" and "load". */
void dom_run_scripts(void);

/* Write the document out as HTML (into out, at most max bytes). */
int dom_serialize(char *out, int max);

/* Web tells the document what's typed in a field (before writing it out). */
void dom_field_sync(int node, const char *value, int checked);

/* Something changed the document since the last dom_serialize(). */
int dom_dirty(void);

/* Events. Returns 1 if a script cancelled what would happen by default. */
int dom_click(int node);
int dom_submit(int form_node);
void dom_input(int node);               /* a field's value changed */
int dom_key(int node, int key);

/* Timers, and the page's own internet requests (fetch / XMLHttpRequest). */
int dom_wants_timer(void);              /* 1: call dom_tick() often */
void dom_tick(void);
const char *dom_next_request(int *id, const char **method, const char **body);
void dom_request_done(int id, int status, const char *url, const char *type, const char *body, int length);

/* What scripts asked Web to do. */
const char *dom_take_navigation(void);  /* location.href = ... */
const char *dom_title(void);            /* document.title, or 0 */

/* Provided by web.c: form fields that belong to element `node`. */
int web_field_value(int node, char *out, int max);      /* -1: no such field */
int web_field_set_value(int node, const char *value);
int web_field_checked(int node);                        /* -1: no such field */
void web_field_set_checked(int node, int on);
int web_focus_node(int node);                           /* focus a field */
void web_scroll_to(int node);

#endif
