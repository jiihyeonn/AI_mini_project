/*
 * sql_client.c  ─  DB 게이트웨이 (조회/등록/수정만, 판단 없음)
 *  ※ SETDB / GETDB / UPDATEDB
 *
 * 명령 목록:
 *   GETDB        : UserTable 단일 컬럼 조회
 *   SETDB        : 회원가입 INSERT (or 수정)
 *   UPDATEDB     : 단일 컬럼 UPDATE (CumMedicine 누적/초기화 포함)
 *   SENSOR       : 센서 데이터 INSERT
 *   CHECK_LIMIT  : 24h 수령횟수 + 누적 수령수 조회 (DOC 전용)
 *   DISPENSE_LOG : DispenseLog INSERT (DOC 전용)
 *
 * 빌드: gcc -o sql_client sql_client.c -lpthread -lmysqlclient
 * 실행: ./sql_client <서버IP> <port> SQL
 */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <arpa/inet.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <pthread.h>
#include <signal.h>
#include <mysql/mysql.h>

#define BUF_SIZE  256
#define NAME_SIZE 20
#define ARR_CNT   8

void* send_msg(void* arg);
void* recv_msg(void* arg);
void  error_handling(char* msg);

char name[NAME_SIZE] = "[Default]";
char msg[BUF_SIZE];

int main(int argc, char* argv[])
{
    int sock;
    struct sockaddr_in serv_addr;
    pthread_t snd_thread, rcv_thread;
    void* thread_return;

    if (argc != 4) {
        printf("Usage : %s <IP> <port> <name>\n", argv[0]);
        exit(1);
    }

    sprintf(name, "%s", argv[3]);

    sock = socket(PF_INET, SOCK_STREAM, 0);
    if (sock == -1)
        error_handling("socket() error");

    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_addr.s_addr = inet_addr(argv[1]);
    serv_addr.sin_port = htons(atoi(argv[2]));

    if (connect(sock, (struct sockaddr*) & serv_addr, sizeof(serv_addr)) == -1)
        error_handling("connect() error");

    sprintf(msg, "[%s:PASSWD]", name);
    write(sock, msg, strlen(msg));
    pthread_create(&rcv_thread, NULL, recv_msg, (void*)&sock);
    pthread_create(&snd_thread, NULL, send_msg, (void*)&sock);

	pthread_join(snd_thread, &thread_return);
	pthread_join(rcv_thread, &thread_return);

	if(sock != -1)
		close(sock);
	return 0;
}


void* send_msg(void* arg)
{
	int* sock = (int*)arg;
	int ret;
	fd_set initset, newset;
	struct timeval tv;
	char name_msg[NAME_SIZE + BUF_SIZE + 2];

	FD_ZERO(&initset);
	FD_SET(STDIN_FILENO, &initset);

	fputs("Input a message! [ID]msg (Default ID:ALLMSG)\n", stdout);
	while (1) {
		memset(msg, 0, sizeof(msg));
		name_msg[0] = '\0';
		tv.tv_sec = 1;
		tv.tv_usec = 0;
		newset = initset;
		ret = select(STDIN_FILENO + 1, &newset, NULL, NULL, &tv);
		if (FD_ISSET(STDIN_FILENO, &newset))
		{
			fgets(msg, BUF_SIZE, stdin);
			if (!strncmp(msg, "quit\n", 5)) {
				*sock = -1;
				return NULL;
			}
			else if (msg[0] != '[')
			{
				strcat(name_msg, "[ALLMSG]");
				strcat(name_msg, msg);
			}
			else
				strcpy(name_msg, msg);
			if (write(*sock, name_msg, strlen(name_msg)) <= 0)
			{
				*sock = -1;
				return NULL;
			}
		}
		if (ret == 0)
		{
			if (*sock == -1)
				return NULL;
		}
	}
}

void* recv_msg(void* arg)
{
	MYSQL* conn;
	MYSQL_ROW sqlrow;
	int res;
	char sql_cmd[300] = { 0 };
	char* host   = "localhost";
	char* user   = "iot";
	char* pass   = "pwiot";
	char* dbname = "SmartDispenser";

	int* sock = (int*)arg;
	int i;
	char* pToken;
	char* pArray[ARR_CNT];

	char name_msg[NAME_SIZE + BUF_SIZE + 1];
	int str_len;

	int   illu;
	float temp, humi;

	conn = mysql_init(NULL);
	puts("MYSQL startup");
	if (!(mysql_real_connect(conn, host, user, pass, dbname, 0, NULL, CLIENT_FOUND_ROWS)))
	{
		fprintf(stderr, "ERROR : %s[%d]\n", mysql_error(conn), mysql_errno(conn));
		exit(1);
	}
	else
		printf("Connection Successful!\n\n");

	while (1) {
		memset(name_msg, 0x0, sizeof(name_msg));
		memset(pArray,   0x0, sizeof(pArray));

		str_len = read(*sock, name_msg, NAME_SIZE + BUF_SIZE);
		if (str_len <= 0)
		{
			*sock = -1;
			break;
		}
		fputs(name_msg, stdout);
		name_msg[str_len] = '\0';
		name_msg[strcspn(name_msg, "\n")] = '\0';
		name_msg[strcspn(name_msg, "\r")] = '\0';

		pToken = strtok(name_msg, "[:@]");
		i = 0;
		while (pToken != NULL)
		{
			pArray[i] = pToken;
			if (++i >= ARR_CNT)
				break;
			pToken = strtok(NULL, "[:@]");
		}

		if (i < 2 || pArray[1] == NULL)
			continue;

		/* ════════════════════════════════════════════════════════
		 * [기능 1] GETDB : 컬럼 값 조회
		 *   수신: [LOG]GETDB@USERID@010303@UserAge
		 *   반환: [LOG]GETDB@010303@UserAge@35 / NOT_FOUND / FAIL
		 * ════════════════════════════════════════════════════════ */
		if (!strcmp(pArray[1], "GETDB"))
		{
			if (i >= 4 && strcmp(pArray[2], "USERID") == 0)
			{
				char target_column[50];

				if (i == 4) {
					strcpy(target_column, "UserName");
				} else {
					strcpy(target_column, pArray[4]);
				}

				printf("[GETDB] UserTable 조회 ➔ ID: %s, 컬럼: %s\n", pArray[3], target_column);

				/* UserID에 따옴표: 010303처럼 0으로 시작하는 ID 보호 */
				sprintf(sql_cmd,
					"SELECT %s FROM UserTable WHERE UserID = '%s'",
					target_column, pArray[3]);

				if (mysql_query(conn, sql_cmd))
				{
					fprintf(stderr, "[GETDB] SQL 오류: %s\n", mysql_error(conn));
					sprintf(sql_cmd, "[%s]GETDB@%s@FAIL\n", pArray[0], pArray[3]);
					write(*sock, sql_cmd, strlen(sql_cmd));
					continue;
				}

				MYSQL_RES *result = mysql_store_result(conn);
				sqlrow = mysql_fetch_row(result);

				if (sqlrow && sqlrow[0] != NULL)
				{
					printf("[GETDB] 조회 성공 ➔ 값: %s\n", sqlrow[0]);
					sprintf(sql_cmd, "[%s]GETDB@%s@%s@%s\n", pArray[0], pArray[3], target_column, sqlrow[0]);
				}
				else
				{
					printf("[GETDB] 조회 실패 ➔ ID 부재 또는 컬럼 오류\n");
					sprintf(sql_cmd, "[%s]GETDB@%s@NOT_FOUND\n", pArray[0], pArray[3]);
				}

				write(*sock, sql_cmd, strlen(sql_cmd));
				mysql_free_result(result);
			}
		}

		/* ════════════════════════════════════════════════════════
		 * [기능 2] SETDB : 회원가입 INSERT 
		 *   수신: [LOG]SETDB@010303@CMJ@26@NULL
		 *   반환: [LOG]SETDB@010303@OK / FAIL
		 * ════════════════════════════════════════════════════════ */
		else if (!strcmp(pArray[1], "SETDB"))
		{
			if (i == 6)
			{
				if (pArray[2] == NULL || strlen(pArray[2]) == 0 ||
					pArray[3] == NULL || strlen(pArray[3]) == 0 ||
					pArray[4] == NULL || strlen(pArray[4]) == 0 ||
					pArray[5] == NULL || strlen(pArray[5]) == 0)
				{
					printf("[SETDB] 등록 거부 ➔ 누적 데이터 누락\n");
					sprintf(sql_cmd, "[%s]SETDB@ERROR@EMPTY_DATA\n", pArray[0]);
					write(*sock, sql_cmd, strlen(sql_cmd));
					continue;
				}

				printf("[SETDB] 무결성 통과 ➔ ID:%s, 이름:%s\n", pArray[2], pArray[3]);

				sprintf(sql_cmd,
					"INSERT INTO UserTable (UserID, UserName, UserAge, Allergy, MedicineCode, CumMedicine) "
					"VALUES ('%s', '%s', %s, '%s', 0, 0) "
					"ON DUPLICATE KEY UPDATE UserName='%s', UserAge=%s, Allergy='%s'",
					pArray[2], pArray[3], pArray[4], pArray[5],
					pArray[3], pArray[4], pArray[5]);

				res = mysql_query(conn, sql_cmd);
				if (!res)
				{
					unsigned long affected = (unsigned long)mysql_affected_rows(conn);
					if (affected == 1)
						printf("[SETDB] 신규 유저 등록 완료 ➔ ID: %s\n", pArray[2]);
					else
						printf("[SETDB] 기존 유저 정보 수정 완료 ➔ ID: %s\n", pArray[2]);

					sprintf(sql_cmd, "[%s]SETDB@%s@OK\n", pArray[0], pArray[2]);
				}
				else
				{
					fprintf(stderr, "[SETDB] SQL 에러: %s\n", mysql_error(conn));
					sprintf(sql_cmd, "[%s]SETDB@%s@FAIL\n", pArray[0], pArray[2]);
				}
				write(*sock, sql_cmd, strlen(sql_cmd));
			}
			else
			{
				printf("[SETDB] 인자 개수 미달\n");
				sprintf(sql_cmd, "[%s]SETDB@ERROR@BAD_PACKET\n", pArray[0]);
				write(*sock, sql_cmd, strlen(sql_cmd));
			}
		}

		/* ════════════════════════════════════════════════════════
		 * [기능 3] UPDATEDB : 단일 컬럼 수정 
		 *   수신: [DOC]UPDATEDB@010303@UserAge@35
		 *         [DOC]UPDATEDB@010303@MedicineCode@1
		 *         [DOC]UPDATEDB@010303@CumMedicine@2   (누적)
		 *         [DOC]UPDATEDB@010303@CumMedicine@0   (초기화)
		 *   반환: [DOC]UPDATEDB@010303@OK / NOT_FOUND / FAIL
		 * ════════════════════════════════════════════════════════ */
		else if (!strcmp(pArray[1], "UPDATEDB"))
		{
			if (i == 5)
			{
				// 1. 알약 누적 개수(CumMedicine)
				if (!strcmp(pArray[3], "CumMedicine"))
				{
					if (atoi(pArray[4]) == 0)
						sprintf(sql_cmd, "UPDATE UserTable SET CumMedicine = 0 WHERE UserID = '%s'", pArray[2]);
					else
						sprintf(sql_cmd, "UPDATE UserTable SET CumMedicine = CumMedicine + %s WHERE UserID = '%s'", pArray[4], pArray[2]);
				}
				// 2. 문자열 컬럼 (UserName, Allergy)
				else if (!strcmp(pArray[3], "UserName") || !strcmp(pArray[3], "Allergy"))
				{
					sprintf(sql_cmd, "UPDATE UserTable SET %s = '%s' WHERE UserID = '%s'", pArray[3], pArray[4], pArray[2]);
				}
				// 3. 숫자형 컬럼 (UserAge, MedicineCode 등)
				else
				{
					sprintf(sql_cmd, "UPDATE UserTable SET %s = %s WHERE UserID = '%s'", pArray[3], pArray[4], pArray[2]);
				}

				printf("[SQL_DB] UPDATEDB 쿼리 실행 ➔ %s\n", sql_cmd);
				res = mysql_query(conn, sql_cmd);

				if (!res)
				{
					unsigned long affected = (unsigned long)mysql_affected_rows(conn);
					if (affected > 0)
					{
						printf("[SQL_DB] DB 수정 성공 ➔ ID:%s의 %s 변경 완료\n", pArray[2], pArray[3]);
						sprintf(sql_cmd, "[%s]UPDATEDB@%s@OK\n", pArray[0], pArray[2]);
					}
					else
					{
						printf("[SQL_DB] 수정 실패 ➔ 존재하지 않는 ID: %s\n", pArray[2]);
						sprintf(sql_cmd, "[%s]UPDATEDB@%s@NOT_FOUND\n", pArray[0], pArray[2]);
					}
				}
				else
				{
					fprintf(stderr, "[SQL_DB] SQL 문법 에러: %s\n", mysql_error(conn));
					sprintf(sql_cmd, "[%s]UPDATEDB@%s@FAIL\n", pArray[0], pArray[2]);
				}
			}
			else
			{
				printf("[SQL_DB] UPDATEDB 인자 개수 오류 (%d개 수신)\n", i);
				sprintf(sql_cmd, "[%s]UPDATEDB@ERROR@BAD_PACKET\n", pArray[0]);
			}

			write(*sock, sql_cmd, strlen(sql_cmd));
		}

		/* ════════════════════════════════════════════════════════
		 * [기능 4] SENSOR : 센서 데이터 INSERT
		 *   수신: [NAME:SENSOR:illu:temp:humi]
		 * ════════════════════════════════════════════════════════ */
		else if (!strcmp(pArray[1], "SENSOR") && i == 5)
		{
			illu = atoi(pArray[2]);
			temp = atof(pArray[3]);
			humi = atof(pArray[4]);
			sprintf(sql_cmd,
				"INSERT INTO sensor(name, date, time, illu, temp, humi) "
				"VALUES('%s', now(), now(), %d, %f, %f)",
				pArray[0], illu, temp, humi);
			res = mysql_query(conn, sql_cmd);
			if (!res)
				printf("[SENSOR] 저장 완료 (%lu rows)\n", (unsigned long)mysql_affected_rows(conn));
			else
				fprintf(stderr, "[SENSOR] 오류: %s\n", mysql_error(conn));
		}

		/* ════════════════════════════════════════════════════════
		 * [기능 5] CHECK_LIMIT : 수령 통계 조회 (DOC 전용)
		 *   수신: [DOC]CHECK_LIMIT@010303
		 *   반환: [DOC]CHECK_LIMIT_RES@010303@<24h횟수>@<누적수>
		 *         [DOC]CHECK_LIMIT_RES@010303@ERROR@ERROR
		 * ════════════════════════════════════════════════════════ */
		else if (!strcmp(pArray[1], "CHECK_LIMIT") && i >= 3)
		{
			printf("\n[CHECK_LIMIT] ID:%s 수령 통계 조회 중...\n", pArray[2]);

			sprintf(sql_cmd,
				"SELECT "
				"(SELECT COUNT(*) FROM DispenseLog "
				" WHERE UserID='%s' AND DispenseTime >= NOW() - INTERVAL 24 HOUR), "
				"CumMedicine "
				"FROM UserTable WHERE UserID='%s'",
				pArray[2], pArray[2]);

			if (mysql_query(conn, sql_cmd) == 0)
			{
				MYSQL_RES* result = mysql_store_result(conn);
				sqlrow = mysql_fetch_row(result);

				if (sqlrow && sqlrow[0] != NULL && sqlrow[1] != NULL)
				{
					printf(" ➔ 24h:%s회 / 누적:%s개\n", sqlrow[0], sqlrow[1]);
					sprintf(sql_cmd, "[%s]CHECK_LIMIT_RES@%s@%s@%s\n",
						pArray[0], pArray[2], sqlrow[0], sqlrow[1]);
				}
				else
				{
					printf(" ➔ 미등록 유저: %s\n", pArray[2]);
					sprintf(sql_cmd, "[%s]CHECK_LIMIT_RES@%s@ERROR@ERROR\n", pArray[0], pArray[2]);
				}
				mysql_free_result(result);
			}
			else
			{
				fprintf(stderr, "[CHECK_LIMIT] SQL 오류: %s\n", mysql_error(conn));
				sprintf(sql_cmd, "[%s]CHECK_LIMIT_RES@%s@ERROR@ERROR\n", pArray[0], pArray[2]);
			}
			write(*sock, sql_cmd, strlen(sql_cmd));
		}

		/* ════════════════════════════════════════════════════════
		 * [기능 6] DISPENSE_LOG : 배출 기록 INSERT (DOC 전용)
		 *   수신: [DOC]DISPENSE_LOG@010303@1
		 *   반환: [DOC]DISPENSE_LOG@010303@OK / FAIL
		 * ════════════════════════════════════════════════════════ */
		else if (!strcmp(pArray[1], "DISPENSE_LOG") && i >= 4)
		{
			printf("\n[DISPENSE_LOG] ID:%s, 코드:%s 기록 중...\n", pArray[2], pArray[3]);

			sprintf(sql_cmd,
				"INSERT INTO DispenseLog (UserID, MedicineCode, DispenseTime) "
				"VALUES ('%s', %s, NOW())",
				pArray[2], pArray[3]);

			if (mysql_query(conn, sql_cmd) == 0)
			{
				printf(" ➔ 기록 완료 (%lu rows)\n", (unsigned long)mysql_affected_rows(conn));
				sprintf(sql_cmd, "[%s]DISPENSE_LOG@%s@OK\n", pArray[0], pArray[2]);
			}
			else
			{
				fprintf(stderr, "[DISPENSE_LOG] SQL 오류: %s\n", mysql_error(conn));
				sprintf(sql_cmd, "[%s]DISPENSE_LOG@%s@FAIL\n", pArray[0], pArray[2]);
			}
			write(*sock, sql_cmd, strlen(sql_cmd));
		}

	} /* end of while(1) */

	mysql_close(conn);
	return NULL;
}

void error_handling(char* msg)
{
	fputs(msg, stderr);
	fputc('\n', stderr);
	exit(1);
}