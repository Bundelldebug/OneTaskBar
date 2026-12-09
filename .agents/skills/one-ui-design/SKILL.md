---
name: one-ui-design
description: Design or review the native One TaskBar companion strip, local widgets, Quick, notifications and nested settings using the project's existing shipped surfaces as the only visual authority. Use for layout, rendering, motion, interaction, accessibility and validation.
---

# One TaskBar의 기존 디자인으로 작업하기

여기서 One UI는 외부 디자인 시스템의 재구현을 뜻하지 않는다. 이 프로젝트에서 사용자가 이미 선택한 모양과 동작을 이어 쓴다. 새 색상표나 반경 세트를 만들지 않는다. 웹 데모가 더 화려해도 현재 앱의 버튼, 캡슐, 글꼴, 슬라이더를 우선한다.

1. 변경할 상태를 먼저 적는다. 예: 접힌 홈 → 펼친 홈 → 빠른 설정 → 연결 상세 → 뒤로. 각 상태의 진입 버튼, 남아야 할 외곽, 포커스 복귀 위치를 표시한다.
2. `docs/HANDOFF.md`로 현재 모드를, `docs/REFERENCE_95_20261204.md`로 사용자가 지정한 영상 구간과 버튼 동작을 확인한다. 비디오 픽셀은 DIP가 아니다. 기존 앱의 기본 폭과 사용자가 바꾼 폭을 존중한다.
3. [구현 계약](references/companion-contract.md)에서 같은 일을 하는 기존 렌더러를 찾는다. 새 뷰는 기존 입력·접근성 경로와 같은 레이아웃 결과를 써야 한다. 새 홈이라고 Quick 자체를 복사하거나 하단 독을 위에 또 올리지 않는다.
4. 상단바에는 읽을 값 하나와 의미 있는 아이콘을 남긴다. 펼친 홈에는 사용 가능한 로컬 제어를 먼저 둔다. 상단바 홈이 시스템 빠른 설정·알림의 기능을 흉내만 내서는 안 된다. 눌렀을 때 실제 대상이 열려야 한다.
5. [근거와 검수](references/evidence.md)의 기존 화면과 직접 비교한다. 모션은 정지 화면이나 타이밍 수치 하나로 검증했다고 하지 않는다. 테스트하지 않은 조건은 별도로 남긴다.
