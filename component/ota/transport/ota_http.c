/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"
#include "ota_internal.h"
#include "lwip_netconf.h"

static int parser_url(char *url, char *host, u16 *port, char *resource, int len)
{
	if (url) {
		char *http = NULL, *pos = NULL;

		http = strstr(url, "http://");
		if (http) { // remove http
			url += strlen("http://");
		}
		_memset(host, 0, len);

		pos = strstr(url, ":");	// get port
		if (pos) {
			_memcpy(host, url, (pos - url));
			pos += 1;
			*port = atoi(pos);
		} else {
			pos = strstr(url, "/");
			if (pos) {
				_memcpy(host, url, (pos - url));
				url = pos;
			}
			*port = 80;
		}
		RTK_LOGI(OTA_TAG, "server: %s\n\r", host);
		RTK_LOGI(OTA_TAG, "port: %d\n\r", *port);

		_memset(resource, 0, len);
		pos = strstr(url, "/");
		if (pos) {
			_memcpy(resource, pos + 1, strlen(pos + 1));
		}
		RTK_LOGI(OTA_TAG, "resource: %s\n\r", resource);

		return OTA_OK;
	}
	return OTA_ERR;
}

static int ota_http_send_request(ota_context_t *ctx)
{
	u8 *request = NULL;
	int ret = -1;

	request = (u8 *)rtos_mem_malloc(strlen("GET /") + strlen(ctx->resource) + strlen(" HTTP/1.1\r\nHost: ")
									+ strlen(ctx->host) + strlen("\r\n\r\n") + 1);
	sprintf((char *)request, "GET /%s HTTP/1.1\r\nHost: %s\r\n\r\n", ctx->resource, ctx->host);
	ret = ota_http_write(ctx, request, strlen((char *)request));
	rtos_mem_free(request);
	return ret;
}

/**
  * @brief  parse a complete http response header.
  * @param  response: the response buffer, NUL-terminated, header ends with "\r\n\r\n"
  * @param  result: The struct that store the useful info from the http response
  * @retval  OTA_OK: got status 200 and Content-Length; OTA_ERR: failed or redirected
  */
static int ota_http_parse_response(ota_context_t *ctx, u8 *response, ota_http_response_t *result)
{
	ota_http_redirect_t *redirect = ctx->redirect;
	char *tmp_ptr;

	redirect->port = 0;
	//Get status code
	result->status_code = atoi((char const *)response + 9);
	if (result->status_code == 302) {
		char *tmp = NULL;
		const char *location1 = "LOCATION";
		const char *location2 = "Location";
		RTK_LOGI(OTA_TAG, "[HTTP] Response 302:%s \r\n", response);

		if ((tmp = strstr((char *)response, location1)) || (tmp = strstr((char *)response, location2))) {
			/* The value ends at the end of its header line, and must stay inside the header */
			char *value = tmp + 10;
			char *header_end = (char *)response + result->header_len;
			char *line_end = value;

			while (line_end < header_end && *line_end != '\r' && *line_end != '\n') {
				line_end++;
			}
			redirect->len = line_end > value ? line_end - value : 0;
			RTK_LOGI(OTA_TAG, "[HTTP] Location len = %d\r\n", redirect->len);
			rtos_mem_free(redirect->url);
			redirect->url = (char *)rtos_mem_zmalloc(redirect->len + 1);
			if (redirect->url == NULL) {
				return OTA_ERR;
			}
			_memcpy(redirect->url, value, redirect->len);
		}
		rtos_mem_free(ctx->host);
		ctx->host = (char *)rtos_mem_zmalloc(redirect->len + 1);
		if (ctx->host == NULL) {
			return OTA_ERR;
		}
		rtos_mem_free(ctx->resource);
		ctx->resource = (char *)rtos_mem_zmalloc(redirect->len + 1);
		if (ctx->resource == NULL) {
			return OTA_ERR;
		}

		parser_url(redirect->url, ctx->host, &redirect->port, ctx->resource, redirect->len + 1);
		rtos_mem_free(redirect->url);
		redirect->url = NULL;
		return OTA_ERR;
	} else if (result->status_code != 200) {
		RTK_LOGI(OTA_TAG, "[HTTP] Response status code: %lu\n", result->status_code);
		return OTA_ERR;
	}

	RTK_LOGI(OTA_TAG, "[HTTP] Response: %s\n", response);

	//Get Content-Length
	if (NULL != (tmp_ptr = strstr((char *)response, "Content-Length")) ||
		NULL != (tmp_ptr = strstr((char *)response, "CONTENT-LENGTH"))) {
		result->body_len = atoi(tmp_ptr + strlen("Content-Length: "));
		return OTA_OK;
	}

	RTK_LOGI(OTA_TAG, "[HTTP] No Content-Length in header\n");
	return OTA_ERR;
}

static int ota_http_recv_response(ota_context_t *ctx)
{
	int read_bytes = 0;
	int remain_len = -1;
	ota_http_response_t rsp_result = {0};
	u32 total = 0;
	u8 *buf = NULL;
	char *header_end = NULL;

	/* One byte is kept as NUL so the header can be handled as a string */
	buf = (u8 *)rtos_mem_zmalloc(OTA_BUF_SIZE);
	if (!buf) {
		RTK_LOGE(OTA_TAG, "[HTTP] Malloc failed\n");
		goto exit;
	}

	/* The header may arrive in any number of pieces, keep reading until the blank line */
	while (header_end == NULL) {
		u32 scan_from = total > 3 ? total - 3 : 0;

		if (total >= OTA_BUF_SIZE - 1) {
			RTK_LOGE(OTA_TAG, "[HTTP] Header too long\n");
			goto exit;
		}
		read_bytes = ota_http_read(ctx, buf + total, OTA_BUF_SIZE - 1 - total);
		if (read_bytes <= 0) {
			RTK_LOGE(OTA_TAG, "[HTTP]  Read socket failed\n");
			goto exit;
		}
		total += read_bytes;
		header_end = strstr((char *)buf + scan_from, "\r\n\r\n");
	}
	rsp_result.header_len = (u32)header_end - (u32)buf + 4;

	/* Body bytes read together with the header must not be scanned as header fields */
	u8 body_first = buf[rsp_result.header_len];
	buf[rsp_result.header_len] = '\0';
	int parse_ret = ota_http_parse_response(ctx, buf, &rsp_result);
	buf[rsp_result.header_len] = body_first;
	if (parse_ret == OTA_ERR) {
		goto exit;
	}

	if (0 == rsp_result.body_len) {
		RTK_LOGI(OTA_TAG, "[HTTP] New firmware size = 0 !\n");
		goto exit;
	} else {
		RTK_LOGI(OTA_TAG, "[HTTP] Download new firmware begin, total size : %lu\n", rsp_result.body_len);
	}

	RTK_LOGI(OTA_TAG, "[HTTP] idx = %lu, rsp_result.header_len = %lu\n", total, rsp_result.header_len);

	remain_len = total - rsp_result.header_len;
	/* Store body bytes received together with the HTTP header; Core layer
	 * will inject them into the download pipeline before the read loop. */
	if (remain_len > 0) {
		ctx->prefill_buf = (u8 *)rtos_mem_malloc(remain_len);
		if (!ctx->prefill_buf) {
			RTK_LOGE(OTA_TAG, "[HTTP] Prefill malloc failed\n");
			remain_len = -1;
			goto exit;
		}
		_memcpy(ctx->prefill_buf, buf + rsp_result.header_len, remain_len);
		ctx->prefill_len = remain_len;
	}

exit:
	if (buf) {
		rtos_mem_free(buf);
	}
	return remain_len;
}

/**
  * @brief  connect to the OTA http server.
  * @param  server_socket: the socket used
  * @param  host: host address of the OTA server
  * @param  port: port of the OTA server
  * @retval  OTA_ERR when connect fail, socket value when connect success
  */
static int ota_http_connect_server(ota_context_t *ctx)
{
	struct sockaddr_in server_addr;
	struct hostent *server;
	int fd = -1;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		RTK_LOGE(OTA_TAG, "[HTTP] Create socket failed\n");
		return OTA_ERR;
	}
	ctx->fd = fd;
	RTK_LOGI(OTA_TAG, "[HTTP] Create socket: %d success!\n", ctx->fd);

	server = gethostbyname(ctx->host);
	if (server == NULL) {
		RTK_LOGE(OTA_TAG, "[HTTP] Get host ip failed\n");
		return OTA_ERR;
	}

	_memset(&server_addr, 0, sizeof(server_addr));
	server_addr.sin_family = AF_INET;
	server_addr.sin_port = htons(ctx->port);
	_memcpy((void *)&server_addr.sin_addr, (void *)server->h_addr, 4);

	if (connect(ctx->fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
		RTK_LOGE(OTA_TAG, "[HTTP] Connect failed\n");
		return OTA_ERR;
	}

	struct timeval timeout = {OTA_RECV_TIMEOUT_SEC, 0};
	if (setsockopt(ctx->fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0) {
		RTK_LOGW(OTA_TAG, "[HTTP] Set receive timeout failed\n");
	}

	RTK_LOGI(OTA_TAG, "[HTTP] Connect success!\n");

	if (ctx->type == OTA_HTTPS) {
		if (ota_http_tls_init(ctx) != OTA_OK) {
			RTK_LOGE(OTA_TAG, "[HTTP] TLS init failed\n");
			return OTA_ERR;
		}
	}
	return OTA_OK;
}

int ota_http_write(ota_context_t *ctx, u8 *buf, int len)
{
	if (ctx->type == OTA_HTTPS) {
		return ota_http_tls_write(ctx, buf, len);
	}
	return write(ctx->fd, buf, len);
}

int ota_http_read(ota_context_t *ctx, u8 *buf, int len)
{
	if (ctx->type == OTA_HTTPS) {
		return ota_http_tls_read(ctx, buf, len);
	}
	return read(ctx->fd, buf, len);
}

int ota_http_connect(ota_context_t *ctx)
{
	if (ota_http_connect_server(ctx) != OTA_OK) {
		return OTA_ERR;
	}

	if (ota_http_send_request(ctx) < 0) {
		RTK_LOGE(OTA_TAG, "[HTTP] Send request failed\n");
		return OTA_ERR;
	}

	if (ota_http_recv_response(ctx) < 0) {
		RTK_LOGE(OTA_TAG, "[HTTP] Parse response failed\n");
		return OTA_ERR;
	}

	return OTA_OK;
}

void ota_http_close(ota_context_t *ctx)
{
	RTK_LOGI(OTA_TAG, "[HTTP] Closing connection...\n");
	if (ctx->fd >= 0) {
		close(ctx->fd);
		ctx->fd = -1;
	}

	if (ctx->type == OTA_HTTPS) {
		ota_http_tls_free(ctx);
	}
	RTK_LOGI(OTA_TAG, "[HTTP] Connection closed\n");
}
