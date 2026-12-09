# 근거 우선순위와 검수

**시각 기준은 One TaskBar 자체뿐이다.** 현재 체크아웃의 코드 및 재현 가능한 현재 앱 화면, 저장소에 기록된 사용자 결정 순으로 대조한다. 모드가 다르면 파일명과 모드를 함께 기록한다. 외부 사례로 로컬 배치·치수·색상·재질을 정하지 않는다.

- `docs/HANDOFF.md`: 현재 빌드·동작 상태 확인. `docs/GLASS_RENDERING.md`: 이미 제거한 liquid contour를 다시 넣지 않는다.
- `docs/REFERENCE_95_20261204.md`: 사용자 데스크톱 영상 분석. 0:40~0:56 Quick 외곽이 내용보다 앞서고, 0:56~1:24 같은 시트 안에서 연결 상세로 바뀐다. 1:24~2:14 알림 그룹, 7:08~7:28 미디어 출력 앵커, 10:12~10:32 편집 중 이웃 항목의 자리 이동을 참고한다. 사용자가 결정한 버튼 및 시트 폭을 임의로 표준화하지 않는다.
- 메인 체크아웃 로컬 비교물(배포하지 않음): `native/out/companion-release/matrix-final/stable-reference-motion/reports/` 아래 reference95-quick.png와 reference-status-notices.png, stable-companion/reports/reference-bar-home.png, 그리고 `native/out/settings-tree/screenshots/`의 설정 개요와 상단바 위젯 설정. 빌드 산출물이 없어도 소스 및 저장소 문서로 판단 가능하다. 개인 기기 이름, 네트워크 식별자, 원본 캡처·영상은 스킬에 복사하지 않는다.

## 아홉 웹 레퍼런스: 동작만 선별

| 직접 참고한 페이지 | 빌릴 원리 / 버릴 것 |
|---|---|
| [Liquid Glass: Action Button](https://liquidglass.onemorethink.dev/docs/action-button) | 눌림을 버튼 경계 안에 한정. 렌즈 왜곡과 재질은 가져오지 않는다. |
| [Transitions: Card Resize](https://transitions.dev/transitions/card-resize/) | 같은 요소가 크기를 바꾸는 연속성. 웹 데모 시간과 반경은 쓰지 않는다. |
| [affectUI: Switch](https://www.affectui.com/components/switch) | 전환 상태와 토글 동작을 분리해 본다. 웹 스위치 모양을 대신 그리지 않는다. |
| [HorizonX](https://horizonx.so/) | 짧은 상태 표시와 장식용 배경을 구별하는 반례. 대기 중 광원·오브를 사용하지 않는다. |
| [BoardUI](https://www.boardui.com/) | 수치와 기간을 구별한다. 홈을 분석 대시보드로 만들지 않는다. |
| [Bencho: Elastic Slider](https://bencho.dev/blocks/elastic-slider) | 드래그 피드백과 실제 값의 경계를 분리한다. 볼륨은 범위를 초과하지 않는다. |
| [beUI: Dynamic Island](https://beui.dev/components/blocks/dynamic-island) | 축소·확장 사이 같은 요소를 추적한다. iOS 모양이나 제스처를 복제하지 않는다. |
| [OriginKit: Flat Disc Covered](https://www.originkit.dev/components/flat-disc-covered) | 보이는 상태의 움직임만 검토한다. 장식용 회전을 추가하지 않는다. |
| [Inspora: Motion](https://www.inspora.design/?category=Motion) | 전환 비교용 색인. 특정 치수나 삼성 기준의 근거로 삼지 않는다. |

코드·에셋·폰트를 설치하거나 재배포하지 않는다. 원리를 기존 네이티브 입력 및 렌더링에 적용한다.

## 완료 전 확인

1. 명/암 및 기존 모드에서 축소→확장→축소를 촬영한다. 기준점 점프, 외곽 색 전환, 한 프레임 번쩍임, 아이콘이 먼저 뜨는 오류가 없어야 한다. 중간에 연속 클릭해도 외곽이 처음으로 되돌아가지 않아야 한다.
2. 최소·기본·넓은 폭, 100/150/200% DPI, 긴 한국어 이름, 밝은/어두운 배경에서 겹침·대비·포커스·클리핑을 비교한다. 상단바의 각 위치에서 추가·이동·재시작 후 배치를 확인한다.
3. 스피커→출력 상세→뒤로, 알림→그룹 펼침→닫기, 설정→내부 옵션→뒤로를 실제 입력으로 확인한다. OS 접근성 설정 및 모션 감소에서도 같은 기능이 남는지 확인한다.
4. 정지/비표시 때 주기적 재그리기와 불필요한 자원 사용이 없는지 비교 측정한다. 격리 데이터와 자체 앱 창만 사용한다. 코드를 읽은 것, 스크린샷이 있는 것, 이번 빌드에서 실제 검증한 것을 구분해 기록한다.
